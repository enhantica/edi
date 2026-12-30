// SPDX-License-Identifier: BSD-3-Clause
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include "fault_interpose.h"

DECLARE_REAL(rename);
DECLARE_REAL(fsync);
static const char* target;
static const char* receipt;
static int late;
static int rival;
static int published;
static int flush_failed;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(rename);
    LOAD_REAL(fsync);
    target = fault_setting("EDI_TEST_FITTED_TARGET");
    receipt = fault_setting("EDI_TEST_FITTED_RECEIPT");
    late = getenv("EDI_TEST_FITTED_LATE") != NULL;
    rival = getenv("EDI_TEST_FITTED_RIVAL") != NULL;
}

static void record(const char* line) {
    int fd = open(receipt, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, line, strlen(line)) != (ssize_t)strlen(line) || close(fd)) abort();
}

int rename(const char* from, const char* to) {
    const char* leaf = strrchr(from, '/');
    const int installing = target && !strcmp(to, target) && leaf && !strcmp(leaf, "/staged");
    if (installing && !late) {
        if (rival) {
            static const char bytes[] = "another program owns this file\n";
            if (rmdir(target) && errno != ENOENT) abort();
            int fd = open(target, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
            if (fd < 0 || write(fd, bytes, sizeof(bytes) - 1) != sizeof(bytes) - 1 || close(fd))
                abort();
            record("a file took the empty reservation before cleanup\n");
        }
        record("refused before installing the fitted project\n");
        errno = EIO;
        return -1;
    }
    const char* back = strrchr(to, '/');
    if (flush_failed && !strcmp(from, target) && back && !strcmp(back, "/staged")) {
        record("rollback rename refused\n");
        errno = EACCES;
        return -1;
    }
    const int result = CACHED_REAL(rename)(from, to);
    if (installing && !result) {
        published = 1;
        record("fitted project installed\n");
    }
    return result;
}

int fsync(int fd) {
    char path[PATH_MAX];
    if (published && !flush_failed && fault_descriptor_path(fd, path, sizeof(path)) &&
        strlen(path) == (size_t)(strrchr(target, '/') - target) &&
        !strncmp(path, target, strlen(path))) {
        flush_failed = 1;
        record("directory flush refused after installation\n");
        errno = EIO;
        return -1;
    }
    return CACHED_REAL(fsync)(fd);
}
