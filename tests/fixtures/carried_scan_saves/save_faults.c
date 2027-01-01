/* SPDX-License-Identifier: BSD-3-Clause
 * List the steps of a save and disturb one of them. A step is a call of the C library below one folder:
 * the chosen file opened or read from its start, any file made, a link, a rename. Nothing happens while
 * the order file is absent.
 *
 * The order file named by EDI_TEST_SAVE_ORDER has seven lines: what to do (list, write, replace, add,
 * fail, stop or nolinks; one of them may stand beside nolinks), the number of the step to do it at, the folder, the base name of the chosen file
 * (* for every file), the chosen file, the file with its new bytes, and the list that gets a line for each step.
 *   write    puts the new bytes into the chosen file itself, before the step
 *   replace  puts a new file with them at its name, before the step
 *   add      puts a new file with them beside the chosen one, under their own file's name, before the step
 *   fail     lets the step fail as on a full or broken disk
 *   stop     ends the program before the step
 *   nolinks  refuses every link, as a disk without hard links does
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
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static int steps;
static __thread int busy;

static ssize_t whole(const char *path, char *into, size_t room) {
    const int file = (int)syscall(SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC, 0);
    if (file < 0) return -1;
    size_t held = 0;
    ssize_t got = 0;
    while (held < room && (got = syscall(SYS_read, file, into + held, room - held)) > 0) held += (size_t)got;
    syscall(SYS_close, file);
    return got < 0 ? -1 : (ssize_t)held;
}

static void put(const char *path, const char *bytes, size_t size, int flags) {
    const int file = (int)syscall(SYS_openat, AT_FDCWD, path, O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0644);
    if (file < 0) return;
    while (size > 0) {
        const ssize_t wrote = syscall(SYS_write, file, bytes, size);
        if (wrote <= 0) break;
        bytes += wrote;
        size -= (size_t)wrote;
    }
    syscall(SYS_close, file);
}

static int ordered(const char *orders, const char *what) { return strstr(orders, what) != NULL; }

/* Count a step and act at the ordered one. Returns the error the call has to fail with, or 0. */
static int act(const char *kind, const char *path, const char *to) {
    const char *order = getenv("EDI_TEST_SAVE_ORDER");
    if (order == NULL || path == NULL || busy) return 0;
    int fails = 0;
    char text[16384];
    const ssize_t size = whole(order, text, sizeof(text) - 1);
    if (size <= 0) {
        steps = 0;
        return 0;
    }
    text[size] = 0;
    char *line[7], *rest = text;
    for (int at = 0; at < 7; ++at)
        if ((line[at] = strsep(&rest, "\n")) == NULL) return 0;
    const size_t folder = strlen(line[2]);
    if (strncmp(path, line[2], folder) != 0 && (to == NULL || strncmp(to, line[2], folder) != 0))
        return 0;
    if (strcmp(kind, "read") == 0 || strcmp(kind, "open") == 0) {
        const char *name = strrchr(path, '/');
        if (name == NULL || (strcmp(line[3], "*") != 0 && strcmp(name + 1, line[3]) != 0)) return 0;
    }
    busy = 1;
    pthread_mutex_lock(&guard);
    const int here = ++steps == atoi(line[1]);
    struct stat place = {0};
    char project[4096];
    snprintf(project, sizeof(project), "%s/project", line[2]);
    stat(project, &place);
    char told[9000];
    const int length = snprintf(told, sizeof(told), "%s\t%s\t%s\t%llu\n", kind, path, to != NULL ? to : "", (unsigned long long)place.st_ino);
    put(line[6], told, (size_t)length, O_APPEND);
    const int adds = ordered(line[0], "add"), replaces = ordered(line[0], "replace");
    if (here && (adds || replaces || ordered(line[0], "write"))) {
        char *bytes = malloc(1 << 20), next[4200], beside[4200];
        const ssize_t held = whole(line[5], bytes, 1 << 20);
        snprintf(next, sizeof(next), "%s/next.dat", line[2]);
        const char *name = strrchr(line[5], '/');
        snprintf(beside, sizeof(beside), "%.*s%s", (int)(strrchr(line[4], '/') - line[4]), line[4], name != NULL ? name : "/");
        const char *target = adds ? beside : line[4];
        if (held > 0 && access(line[4], F_OK) == 0) {
            put(replaces ? next : target, bytes, (size_t)held, O_TRUNC);
            if (replaces) syscall(SYS_renameat2, AT_FDCWD, next, AT_FDCWD, target, 0);
            put(line[6], "done\n", 5, O_APPEND);
        }
        free(bytes);
    }
    if (here && ordered(line[0], "stop")) syscall(SYS_exit_group, 86);
    if (here && ordered(line[0], "fail")) fails = strcmp(kind, "rename") == 0 ? EIO : ENOSPC;
    if (ordered(line[0], "nolinks") && strcmp(kind, "link") == 0) fails = EPERM;
    pthread_mutex_unlock(&guard);
    busy = 0;
    return fails;
}

static int step(const char *kind, const char *path, const char *to) {
    const int error = errno;
    const int fails = act(kind, path, to);
    errno = error;
    return fails;
}

static const char *of_file(int file, char *into, size_t room) {
    char link[64];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", file);
    const ssize_t size = readlink(link, into, room - 1);
    if (size <= 0) return NULL;
    into[size] = 0;
    return into;
}

#define REAL(name) \
    static __typeof__(&name) real; \
    if (real == NULL) real = (__typeof__(&name))dlsym(RTLD_NEXT, #name)
#define STEP(kind, path, to, failed) \
    do { \
        const int wrong = step(kind, path, to); \
        if (wrong != 0) { \
            errno = wrong; \
            return failed; \
        } \
    } while (0)
#define KIND(flags) (((flags) & (O_WRONLY | O_RDWR | O_CREAT)) != 0 ? "create" : "open")

#define OPEN(name) \
    int name(const char *path, int flags, ...) { \
        REAL(name); \
        va_list more; \
        va_start(more, flags); \
        const mode_t mode = (flags & (O_CREAT | O_TMPFILE)) != 0 ? va_arg(more, mode_t) : 0; \
        va_end(more); \
        STEP(KIND(flags), path, NULL, -1); \
        return real(path, flags, mode); \
    }
OPEN(open)
OPEN(open64)
#define OPENAT(name) \
    int name(int at, const char *path, int flags, ...) { \
        REAL(name); \
        va_list more; \
        va_start(more, flags); \
        const mode_t mode = (flags & (O_CREAT | O_TMPFILE)) != 0 ? va_arg(more, mode_t) : 0; \
        va_end(more); \
        STEP(KIND(flags), path, NULL, -1); \
        return real(at, path, flags, mode); \
    }
OPENAT(openat)
OPENAT(openat64)
#define FOPEN(name) \
    FILE *name(const char *path, const char *mode) { \
        REAL(name); \
        STEP(mode[0] == 'r' && strchr(mode, '+') == NULL ? "open" : "create", path, NULL, NULL); \
        return real(path, mode); \
    }
FOPEN(fopen)
FOPEN(fopen64)

static void reading(int file, off_t at) {
    char path[4096];
    if (getenv("EDI_TEST_SAVE_ORDER") == NULL || at != 0) return;
    const int error = errno;
    if (of_file(file, path, sizeof(path)) != NULL) step("read", path, NULL);
    errno = error;
}
ssize_t read(int file, void *into, size_t length) {
    REAL(read);
    reading(file, lseek(file, 0, SEEK_CUR));
    return real(file, into, length);
}
ssize_t pread(int file, void *into, size_t length, off_t at) {
    REAL(pread);
    reading(file, at);
    return real(file, into, length, at);
}
ssize_t pread64(int file, void *into, size_t length, off64_t at) { return pread(file, into, length, at); }

int link(const char *from, const char *to) {
    REAL(link);
    STEP("link", from, to, -1);
    return real(from, to);
}
int linkat(int one, const char *from, int other, const char *to, int flags) {
    REAL(linkat);
    STEP("link", from, to, -1);
    return real(one, from, other, to, flags);
}
int rename(const char *from, const char *to) {
    REAL(rename);
    STEP("rename", from, to, -1);
    return real(from, to);
}
int renameat(int one, const char *from, int other, const char *to) {
    REAL(renameat);
    STEP("rename", from, to, -1);
    return real(one, from, other, to);
}
int renameat2(int one, const char *from, int other, const char *to, unsigned flags) {
    REAL(renameat2);
    STEP("rename", from, to, -1);
    return real(one, from, other, to, flags);
}
