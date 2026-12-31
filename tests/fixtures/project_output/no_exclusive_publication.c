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
DECLARE_REAL(link);
DECLARE_REAL(linkat);
DECLARE_REAL(renameat);
DECLARE_REAL(close);
DECLARE_REAL(write);
static const char* parent;
static const char* name;
static const char* receipt;
static const char* mode;
static int planted;
static int wrote_prefix;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(syscall);
    LOAD_REAL(link);
    LOAD_REAL(linkat);
    LOAD_REAL(renameat);
    LOAD_REAL(close);
    LOAD_REAL(write);
    parent = fault_setting("EDI_TEST_PUBLICATION_PARENT");
    name = fault_setting("EDI_TEST_PUBLICATION_NAME");
    receipt = fault_setting("EDI_TEST_PUBLICATION_RECEIPT");
    mode = fault_setting("EDI_TEST_PUBLICATION_MODE");
}

static int under_parent(const char* entry) {
    return parent && !strncmp(entry, parent, strlen(parent)) && entry[strlen(parent)] == '/';
}

static int acting(const char* operation) {
    return mode && !strcmp(mode, operation);
}

static int selected_name(const char* entry) {
    if (acting("preserve-copy"))
        return strchr(entry, '/') == NULL && strncmp(entry, name, strlen(name)) == 0;
    return strcmp(entry, name) == 0;
}

static int selected(int fd, const char* entry) {
    char path[PATH_MAX];
    if (!name || !parent) return 0;
    if (entry[0] == '/')
        return under_parent(entry) && selected_name(entry + strlen(parent) + 1);
    return selected_name(entry) && fault_descriptor_path(fd, path, sizeof(path)) &&
           !strcmp(path, parent);
}

static void record(const char* line) {
    int fd = open(receipt, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || CACHED_REAL(write)(fd, line, strlen(line)) != (ssize_t)strlen(line) ||
        CACHED_REAL(close)(fd)) abort();
}

static void foreign_file(int fd, const char* entry) {
    static const char bytes[] = "another writer's file\n";
    int file = openat(fd, entry, O_WRONLY | O_EXCL | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0 || CACHED_REAL(write)(file, bytes, sizeof(bytes) - 1) != sizeof(bytes) - 1 ||
        CACHED_REAL(close)(file)) abort();
}

static void other_writer(int fd, const char* entry) {
    if (planted || !acting("take-file")) return;
    foreign_file(fd, entry);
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

static void replace_reserved_name(int fd, const char* entry, off_t size) {
    if (CACHED_REAL(renameat)(fd, entry, fd, "earlier-owner-held")) abort();
    if (size < 0) {
        foreign_file(fd, entry);
    } else {
        const int file = openat(fd, entry, O_WRONLY | O_EXCL | O_CREAT | O_CLOEXEC, 0600);
        char bytes[4096], line[64] = "rival size ";
        memset(bytes, 'R', sizeof(bytes));
        if (file < 0 || size == 0) abort();
        for (off_t left = size; left > 0;) {
            const size_t count = left < (off_t)sizeof(bytes) ? (size_t)left : sizeof(bytes);
            const ssize_t sent = CACHED_REAL(write)(file, bytes, count);
            if (sent <= 0) abort();
            left -= sent;
        }
        if (CACHED_REAL(close)(file)) abort();
        size_t end = strlen(line);
        end += fault_unsigned(line + end, (unsigned long long)size);
        line[end++] = '\n';
        line[end] = 0;
        record(line);
    }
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
    if (selected(to, target)) {
        if (acting("link-denied")) {
            record("hard link denied\n");
            errno = EACCES;
            return -1;
        }
        record("hard link unsupported\n");
        errno = ENOTSUP;
        return -1;
    }
    return CACHED_REAL(linkat)(from, source, to, target, flags);
}

int link(const char* source, const char* target) {
    if (acting("preserve-copy") && selected(AT_FDCWD, target)) {
        record("earlier archive hard link unsupported\n");
        errno = ENOTSUP;
        return -1;
    }
    return CACHED_REAL(link)(source, target);
}

int renameat2(int from, const char* source, int to, const char* target, unsigned int flags) {
    return (int)publication_syscall(SYS_renameat2, from, (long)source, to, (long)target, flags, 0);
}

static int destination_file(int fd) {
    char path[PATH_MAX];
    return fault_descriptor_path(fd, path, sizeof(path)) && selected(AT_FDCWD, path);
}

static void replace_public_name(off_t size) {
    const int dir = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0) abort();
    replace_reserved_name(dir, name, size);
    if (CACHED_REAL(close)(dir)) abort();
}

int close(int fd) {
    const int replace = !planted && acting("rival-after-close") && destination_file(fd);
    struct stat completed;
    if (replace && fstat(fd, &completed)) abort();
    const int result = CACHED_REAL(close)(fd);
    if (replace && result == 0) replace_public_name(completed.st_size);
    return result;
}

ssize_t write(int fd, const void* bytes, size_t count) {
    if (count && (acting("full-disk") || acting("rival-name") || acting("preserve-copy")) &&
        destination_file(fd)) {
        if (!wrote_prefix) {
            const ssize_t sent = CACHED_REAL(write)(fd, bytes, count < 64 ? count : 64);
            if (sent <= 0) abort();
            wrote_prefix = 1;
            record("prefix written before ENOSPC\n");
            if (acting("preserve-copy")) return sent;
            if (acting("rival-name") && !planted) replace_public_name(-1);
        }
        errno = ENOSPC;
        return -1;
    }
    return CACHED_REAL(write)(fd, bytes, count);
}
