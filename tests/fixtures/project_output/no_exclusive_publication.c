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
DECLARE_REAL(renameat);
DECLARE_REAL(mkdirat);
DECLARE_REAL(mkdir);
DECLARE_REAL(write);
static const char* parent;
static const char* name;
static const char* receipt;
static const char* mode;
static int planted;
static int wrote_prefix;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(syscall);
    LOAD_REAL(linkat);
    LOAD_REAL(renameat);
    LOAD_REAL(mkdirat);
    LOAD_REAL(mkdir);
    LOAD_REAL(write);
    parent = fault_setting("EDI_TEST_PUBLICATION_PARENT");
    name = fault_setting("EDI_TEST_PUBLICATION_NAME");
    receipt = fault_setting("EDI_TEST_PUBLICATION_RECEIPT");
    mode = fault_setting("EDI_TEST_PUBLICATION_MODE");
}

static int under_parent(const char* entry) {
    return parent && !strncmp(entry, parent, strlen(parent)) && entry[strlen(parent)] == '/';
}

static int selected(int fd, const char* entry) {
    char path[PATH_MAX];
    if (!name || !parent) return 0;
    if (entry[0] == '/')
        return under_parent(entry) && !strcmp(entry + strlen(parent) + 1, name);
    return !strcmp(name, entry) && fault_descriptor_path(fd, path, sizeof(path)) &&
           !strcmp(path, parent);
}

static int acting(const char* operation) {
    return mode && !strcmp(mode, operation);
}

static void record(const char* line) {
    int fd = open(receipt, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || CACHED_REAL(write)(fd, line, strlen(line)) != (ssize_t)strlen(line) ||
        close(fd)) abort();
}

static void foreign_file(int fd, const char* entry) {
    static const char bytes[] = "another writer's file\n";
    int file = openat(fd, entry, O_WRONLY | O_EXCL | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0 || CACHED_REAL(write)(file, bytes, sizeof(bytes) - 1) != sizeof(bytes) - 1 ||
        close(file)) abort();
}

static void other_writer(int fd, const char* entry) {
    if (planted || (!acting("take-folder") && !acting("take-zip"))) return;
    if (acting("take-folder")) {
        if (CACHED_REAL(mkdirat)(fd, entry, 0700)) abort();
    } else {
        foreign_file(fd, entry);
    }
    struct stat created;
    if (fstatat(fd, entry, &created, AT_SYMLINK_NOFOLLOW)) abort();
    char line[64] = "late inode ";
    size_t end = strlen(line);
    end += fault_unsigned(line + end, created.st_ino);
    line[end++] = '\n';
    line[end] = 0;
    record(line);
    planted = 1;
}

static void replace_reserved_name(int fd, const char* entry) {
    if (CACHED_REAL(renameat)(fd, entry, fd, "earlier-owner-held")) abort();
    foreign_file(fd, entry);
    planted = 1;
    record("rival written after reservation\n");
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
    const char* leaf = strrchr(target, '/');
    if (selected(to, target) ||
        (under_parent(target) && leaf && !strcmp(leaf, "/.edi-link-check"))) {
        record("hard link unsupported\n");
        errno = ENOTSUP;
        return -1;
    }
    return CACHED_REAL(linkat)(from, source, to, target, flags);
}


int renameat2(int from, const char* source, int to, const char* target, unsigned int flags) {
    return (int)publication_syscall(SYS_renameat2, from, (long)source, to, (long)target, flags, 0);
}

static void rival_member(int fd, const char* entry, int result) {
    if (!result && !planted && acting("rival-member") && selected(fd, entry)) {
        const int folder = openat(fd, entry, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
        if (folder < 0) abort();
        foreign_file(folder, "project.edi");
        if (close(folder)) abort();
        planted = 1;
        record("rival written after reservation\n");
    }
}

int mkdirat(int fd, const char* entry, mode_t permissions) {
    const int result = CACHED_REAL(mkdirat)(fd, entry, permissions);
    rival_member(fd, entry, result);
    return result;
}

int mkdir(const char* entry, mode_t permissions) {
    const int result = CACHED_REAL(mkdir)(entry, permissions);
    rival_member(AT_FDCWD, entry, result);
    return result;
}

int renameat(int from, const char* source, int to, const char* target) {
    // Exercise the older reservation-then-rename route at the last possible moment.
    if (!planted && (acting("rival-name") || acting("rival-name-complete")) &&
        selected(to, target))
        replace_reserved_name(to, target);
    return CACHED_REAL(renameat)(from, source, to, target);
}

ssize_t write(int fd, const void* bytes, size_t count) {
    const int complete = acting("rival-name-complete");
    if (count && (acting("full-disk") || acting("rival-name") || complete)) {
        char path[PATH_MAX], output[PATH_MAX];
        const int length = snprintf(output, sizeof(output), "%s/%s%s", parent, name,
                                    !strchr(name, '.') ? "/experiments/hrpt.edi" : "");
        if (length < 0 || (size_t)length >= sizeof(output)) abort();
        if (fault_descriptor_path(fd, path, sizeof(path)) && !strcmp(path, output)) {
            if (complete) {
                const int dir = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                if (dir < 0) abort();
                replace_reserved_name(dir, name);
                if (close(dir)) abort();
                return CACHED_REAL(write)(fd, bytes, count);
            }
            if (!wrote_prefix) {
                if (CACHED_REAL(write)(fd, bytes, count < 64 ? count : 64) <= 0) abort();
                wrote_prefix = 1;
                record("prefix written before ENOSPC\n");
                if (acting("rival-name") && !planted) {
                    const int dir = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                    if (dir < 0) abort();
                    replace_reserved_name(dir, name);
                    if (close(dir)) abort();
                }
            }
            errno = ENOSPC;
            return -1;
        }
    }
    return CACHED_REAL(write)(fd, bytes, count);
}
