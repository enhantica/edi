// SPDX-License-Identifier: BSD-3-Clause
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <sys/stat.h>
#include "fault_interpose.h"
#ifdef __linux__
#include <linux/fs.h>
#include <sys/syscall.h>
DECLARE_REAL(syscall);
#endif

DECLARE_REAL(fwrite);
DECLARE_REAL(rename);
static const char* destination;
static const char* mode;
static const char* receipt;
static char staging_prefix[PATH_MAX];
static int arrived;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(fwrite);
    LOAD_REAL(rename);
#ifdef __linux__
    LOAD_REAL(syscall);
#endif
    destination = fault_setting("EDI_TEST_DOWNLOAD_DESTINATION");
    mode = fault_setting("EDI_TEST_DOWNLOAD_MODE");
    receipt = fault_setting("EDI_TEST_DOWNLOAD_RECEIPT");
    if (mode && strcmp(mode, "stop")) {
        const char* name = strrchr(destination, '/');
        if (!name) abort();
        const int length = snprintf(staging_prefix, sizeof(staging_prefix), "%.*s/.%s.",
                                    (int)(name - destination), destination, name + 1);
        if (length < 0 || (size_t)length >= sizeof(staging_prefix)) abort();
    }
}

static void record(const char* note) {
    int fd = open(receipt, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, note, strlen(note)) != (ssize_t)strlen(note) || close(fd)) abort();
}

size_t FAULT(fwrite)(const void* data, size_t size, size_t count, FILE* stream) {
    char path[PATH_MAX];
    const char* member = NULL;
    if (mode && strcmp(mode, "stop") && size == 1 && count > 64 &&
        fault_descriptor_path(fault_fileno(stream), path, sizeof(path)) &&
        !strncmp(path, staging_prefix, strlen(staging_prefix)))
        member = strstr(path + strlen(staging_prefix), ".unpacking/");
    if (member && !strcmp(member, ".unpacking/case/pattern.xye")) {
        if (!strcmp(mode, "disk-full")) {
            if (CACHED_REAL(fwrite)(data, 1, 64, stream) != 64 || fflush(stream)) abort();
            record("wrote 64 bytes before ENOSPC\n");
            errno = ENOSPC;
            return 64;
        }
        if (!arrived) {
            static const char owned[] = "another program restored this folder\n";
            if (!strcmp(mode, "no-exclusive-link-arrival")) {
                if (symlink("../outside", destination)) abort();
            } else {
                const int is_file = !strcmp(mode, "no-exclusive-file-arrival");
                if (!is_file && mkdir(destination, 0700)) abort();
                const int folder = is_file ? AT_FDCWD : open(destination, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                if (!is_file && folder < 0) abort();
                const int file = openat(folder, is_file ? destination : "notes.txt",
                                        O_WRONLY | O_CREAT | O_EXCL, 0600);
                if (file < 0 || write(file, owned, sizeof(owned) - 1) != sizeof(owned) - 1 ||
                    close(file) || (!is_file && close(folder))) abort();
            }
            struct stat rival;
            if (lstat(destination, &rival)) abort();
            char line[64] = "rival inode ";
            size_t end = strlen(line);
            end += fault_unsigned(line + end, rival.st_ino);
            line[end++] = '\n';
            line[end] = 0;
            record(line);
            arrived = 1;
            record("rival entry created during unpack\n");
        }
    }
    return CACHED_REAL(fwrite)(data, size, count, stream);
}
INTERPOSE(fwrite)

int FAULT(rename)(const char* from, const char* to) {
    const int result = CACHED_REAL(rename)(from, to);
    const char* leaf = strrchr(to, '/');
    if (result == 0 && mode && !strcmp(mode, "stop") && !strcmp(from, destination) &&
        strstr(to, ".crysta-save-") && leaf && !strcmp(leaf, "/previous")) {
        record("stopped after moving the earlier project aside\n");
        _exit(86);
    }
    return result;
}
INTERPOSE(rename)

#ifdef __linux__
// Forward the six argument words intact for every other Linux syscall.
long download_syscall(long, long, long, long, long, long, long) __asm__("syscall");
long download_syscall(long number, long a, long b, long c, long d, long e, long f) {
    if (number == SYS_renameat2 && e == RENAME_NOREPLACE && mode && !strncmp(mode, "no-exclusive-", sizeof("no-exclusive-") - 1)) {
        const char* name = strrchr(destination, '/');
        char parent[PATH_MAX];
        if (name && !strcmp(name + 1, (const char*)d) &&
            fault_descriptor_path((int)c, parent, sizeof(parent)) &&
            strlen(parent) == (size_t)(name - destination) &&
            !strncmp(parent, destination, strlen(parent))) {
            record("exclusive rename unsupported\n");
            errno = ENOTSUP;
            return -1;
        }
    }
    if (!CACHED_REAL(syscall)) LOAD_REAL(syscall);
    return CACHED_REAL(syscall)(number, a, b, c, d, e, f);
}
#endif
