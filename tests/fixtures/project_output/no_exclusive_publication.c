// SPDX-License-Identifier: BSD-3-Clause
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <linux/fs.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include "fault_interpose.h"

DECLARE_REAL(syscall);
DECLARE_REAL(linkat);
static const char* parent;
static const char* name;
static const char* receipt;
static const char* late;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(syscall);
    LOAD_REAL(linkat);
    parent = fault_setting("EDI_TEST_PUBLICATION_PARENT");
    name = fault_setting("EDI_TEST_PUBLICATION_NAME");
    receipt = fault_setting("EDI_TEST_PUBLICATION_RECEIPT");
    late = fault_setting("EDI_TEST_PUBLICATION_LATE");
}

static int selected(int fd, const char* entry) {
    char path[PATH_MAX];
    return name && parent && !strcmp(name, entry) &&
           fault_descriptor_path(fd, path, sizeof(path)) && !strcmp(path, parent);
}

static void record(const char* line) {
    int fd = open(receipt, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, line, strlen(line)) != (ssize_t)strlen(line) || close(fd)) abort();
}

static void other_writer(int fd, const char* entry) {
    if (!late) return;
    if (!strcmp(late, "folder")) {
        if (mkdirat(fd, entry, 0700)) abort();
    } else {
        static const char bytes[] = "another writer's file\n";
        int file = openat(fd, entry, O_WRONLY | O_EXCL | O_CREAT | O_CLOEXEC, 0600);
        if (file < 0 || write(file, bytes, sizeof(bytes) - 1) != sizeof(bytes) - 1 ||
            close(file)) abort();
    }
    struct stat created;
    if (fstatat(fd, entry, &created, AT_SYMLINK_NOFOLLOW)) abort();
    char line[64] = "late inode ";
    size_t end = strlen(line);
    end += fault_unsigned(line + end, created.st_ino);
    line[end++] = '\n';
    line[end] = 0;
    record(line);
    late = NULL;
}

// Linux's syscall ABI passes up to six argument words. Forward those words unchanged
// without reading past a C varargs list, including for calls unrelated to publication.
long publication_syscall(long, long, long, long, long, long, long) __asm__("syscall");
long publication_syscall(long number, long a, long b, long c, long d, long e, long f) {
    if (number == SYS_renameat2 && e == RENAME_NOREPLACE && selected((int)c, (const char*)d)) {
        other_writer((int)c, (const char*)d);
        record("exclusive rename unsupported\n");
        errno = ENOTSUP;
        return -1;
    }
    return CACHED_REAL(syscall)(number, a, b, c, d, e, f);
}

int linkat(int from, const char* source, int to, const char* target, int flags) {
    if (selected(to, target)) {
        record("hard link unsupported\n");
        errno = ENOTSUP;
        return -1;
    }
    return CACHED_REAL(linkat)(from, source, to, target, flags);
}
