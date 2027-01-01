/* SPDX-License-Identifier: BSD-3-Clause
 * Act while the program reads one chosen file: rewrite it half way through a reading, take another
 * file away, or slow down the readings of a whole folder. Nothing happens while the order file is
 * absent, and every other file and every call outside the order reaches the C library unchanged.
 *
 * The order file named by EDI_TEST_COPY_ORDER has five lines: mode (rewrite, remove or slow), the
 * reading to act on (1 for the first), the chosen file, then the replacement bytes or the file to take
 * away, and the receipt. For slow the second line is the wait in milliseconds before each file is read
 * from its start, the third is any file of the folder, and the fourth is not used.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define CLONE_FILE 0x40049409 /* FICLONE, without needing the kernel's headers */

struct order {
    char text[16384];
    char *mode, *chosen, *other, *receipt;
    int reading;
};

static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static int readings, done;

static ssize_t whole(const char *path, char *into, size_t room) {
    const int file = (int)syscall(SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC, 0);
    if (file < 0) return -1;
    size_t held = 0;
    ssize_t got = 0;
    while (held < room && (got = syscall(SYS_read, file, into + held, room - held)) > 0) held += (size_t)got;
    syscall(SYS_close, file);
    return got < 0 ? -1 : (ssize_t)held;
}

static void receipt(const struct order *order, const char *word) {
    const int file = (int)syscall(SYS_openat, AT_FDCWD, order->receipt, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (file < 0) return;
    (void)syscall(SYS_write, file, word, strlen(word));
    syscall(SYS_close, file);
}

/* Whether `file` is the chosen one and the order stands. */
static int ordered(int file, struct order *order, struct stat *seen) {
    const char *path = getenv("EDI_TEST_COPY_ORDER");
    if (path == NULL) return 0;
    const ssize_t size = whole(path, order->text, sizeof(order->text) - 1);
    if (size <= 0) {
        readings = done = 0;
        return 0;
    }
    order->text[size] = 0;
    char *lines[5], *rest = order->text;
    for (int line = 0; line < 5; ++line)
        if ((lines[line] = strsep(&rest, "\n")) == NULL) return 0;
    order->mode = lines[0];
    order->reading = atoi(lines[1]);
    order->chosen = lines[2];
    order->other = lines[3];
    order->receipt = lines[4];
    struct stat chosen;
    return fstat(file, seen) == 0 && S_ISREG(seen->st_mode) && stat(order->chosen, &chosen) == 0 &&
           chosen.st_dev == seen->st_dev && chosen.st_ino == seen->st_ino;
}

/* Whether `file` lies in the folder of the file the order names. */
static int beside(int file, const char *chosen) {
    char link[64], path[4096];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", file);
    const ssize_t size = readlink(link, path, sizeof(path) - 1);
    const char *end = strrchr(chosen, '/');
    if (size <= 0 || end == NULL) return 0;
    path[size] = 0;
    const size_t folder = (size_t)(end - chosen) + 1;
    return strncmp(path, chosen, folder) == 0 && strchr(path + folder, '/') == NULL;
}

/* Wait before a file of the folder is read from its start, outside the guard, so other threads go on. */
static void slow_down(int file, off_t at, size_t length) {
    const char *path = getenv("EDI_TEST_COPY_ORDER");
    if (path == NULL || at != 0 || length == 0) return;
    char text[16384];
    const ssize_t size = whole(path, text, sizeof(text) - 1);
    if (size <= 0) return;
    text[size] = 0;
    struct order order = {.mode = NULL};
    char *lines[5], *rest = text;
    for (int line = 0; line < 5; ++line)
        if ((lines[line] = strsep(&rest, "\n")) == NULL) return;
    if (strcmp(lines[0], "slow") != 0 || !beside(file, lines[2])) return;
    order.receipt = lines[4];
    receipt(&order, "slowed");
    const long wait = atol(lines[1]);
    const struct timespec step = {wait / 1000, wait % 1000 * 1000 * 1000};
    nanosleep(&step, NULL);
}

/* The same size, as a program that writes its file again leaves it; the write time moves on. */
static void rewrite(const struct order *order, const struct stat *was) {
    char *bytes = malloc((size_t)was->st_size + 1);
    const int file = (int)syscall(SYS_openat, AT_FDCWD, order->chosen, O_WRONLY | O_CLOEXEC, 0);
    if (bytes != NULL && file >= 0 && whole(order->other, bytes, (size_t)was->st_size + 1) == was->st_size &&
        syscall(SYS_pwrite64, file, bytes, was->st_size, 0) == was->st_size)
        receipt(order, "rewritten");
    if (file >= 0) syscall(SYS_close, file);
    free(bytes);
}

/* The state one intercepted reading is in: whether to cut it short, and to rewrite the file after it. */
struct turn {
    int act;
    struct order order;
    struct stat seen;
};

static void before(int file, off_t at, size_t *length, struct turn *turn) {
    const int error = errno;
    turn->act = 0;
    slow_down(file, at, *length);
    pthread_mutex_lock(&guard);
    if (ordered(file, &turn->order, &turn->seen) && strcmp(turn->order.mode, "slow") != 0 && !done && at == 0 && *length > 0 && ++readings == turn->order.reading) {
        done = 1;
        const int removes = strcmp(turn->order.mode, "remove") == 0;
        if (removes && syscall(SYS_unlinkat, AT_FDCWD, turn->order.other, 0) == 0) receipt(&turn->order, "removed");
        turn->act = !removes;
        if (turn->act && *length > (size_t)turn->seen.st_size / 2) *length = (size_t)turn->seen.st_size / 2;
    }
    pthread_mutex_unlock(&guard);
    errno = error;
}

static void after(const struct turn *turn) {
    const int error = errno;
    if (turn->act) rewrite(&turn->order, &turn->seen);
    errno = error;
}

#define REAL(name) \
    static __typeof__(&name) real; \
    if (real == NULL) real = (__typeof__(&name))dlsym(RTLD_NEXT, #name)

ssize_t read(int file, void *into, size_t length) {
    REAL(read);
    struct turn turn;
    before(file, lseek(file, 0, SEEK_CUR), &length, &turn);
    const ssize_t got = real(file, into, length);
    after(&turn);
    return got;
}

ssize_t pread(int file, void *into, size_t length, off_t at) {
    REAL(pread);
    struct turn turn;
    before(file, at, &length, &turn);
    const ssize_t got = real(file, into, length, at);
    after(&turn);
    return got;
}

ssize_t pread64(int file, void *into, size_t length, off64_t at) { return pread(file, into, length, at); }

ssize_t sendfile(int to, int file, off_t *at, size_t length) {
    REAL(sendfile);
    struct turn turn;
    before(file, at != NULL ? *at : lseek(file, 0, SEEK_CUR), &length, &turn);
    const ssize_t got = real(to, file, at, length);
    after(&turn);
    return got;
}

ssize_t sendfile64(int to, int file, off64_t *at, size_t length) { return sendfile(to, file, at, length); }

ssize_t copy_file_range(int file, off64_t *at, int to, off64_t *to_at, size_t length, unsigned flags) {
    REAL(copy_file_range);
    struct turn turn;
    before(file, at != NULL ? *at : lseek(file, 0, SEEK_CUR), &length, &turn);
    const ssize_t got = real(file, at, to, to_at, length, flags);
    after(&turn);
    return got;
}

/* A clone takes the whole file at once and would pass the reading by: refused for the chosen file, as
 * most disks refuse it, so the copy reads the bytes. */
int ioctl(int file, unsigned long request, ...) {
    REAL(ioctl);
    va_list arguments;
    va_start(arguments, request);
    void *argument = va_arg(arguments, void *);
    va_end(arguments);
    if (request == CLONE_FILE) {
        struct order order;
        struct stat seen;
        pthread_mutex_lock(&guard);
        const int chosen = ordered((int)(long)argument, &order, &seen);
        pthread_mutex_unlock(&guard);
        if (chosen) {
            errno = EOPNOTSUPP;
            return -1;
        }
    }
    return real(file, request, argument);
}
