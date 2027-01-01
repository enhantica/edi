// SPDX-License-Identifier: BSD-3-Clause
// Stop a real archive writer after it has filled the private file and before publication.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <limits.h>
#include <signal.h>
#include "fault_interpose.h"

DECLARE_REAL(fsync);
static const char* parent;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(fsync);
    parent = fault_setting("EDI_TEST_ARCHIVE_PARENT");
}

int FAULT(fsync)(int fd) {
    char path[PATH_MAX];
    if (parent && fault_descriptor_path(fd, path, sizeof(path))) {
        const size_t length = strlen(parent);
        const char* leaf = strrchr(path, '/');
        if (strncmp(path, parent, length) == 0 && strncmp(path + length, "/publish-", 9) == 0 &&
            leaf && strcmp(leaf, "/archive") == 0) {
            struct iovec parts[] = {fault_text("archive-draft "), fault_text(path), fault_text("\n")};
            const size_t size = parts[0].iov_len + parts[1].iov_len + parts[2].iov_len;
            if (writev(STDOUT_FILENO, parts, 3) != (ssize_t)size || raise(SIGSTOP)) abort();
        }
    }
    return CACHED_REAL(fsync)(fd);
}

INTERPOSE(fsync);
