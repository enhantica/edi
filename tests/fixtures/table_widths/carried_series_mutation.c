// SPDX-License-Identifier: BSD-3-Clause
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../project_output/fault_interpose.h"

DECLARE_REAL(mkdir);
static off_t offset;
static unsigned char value;
static const char* stage_prefix;
static const char* arm_path;
static const char* receipt_path;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(mkdir);
    stage_prefix = fault_setting("EDI_TEST_SERIES_STAGE_PREFIX");
    arm_path = fault_setting("EDI_TEST_SERIES_ARM");
    receipt_path = fault_setting("EDI_TEST_SERIES_RECEIPT");
    const char* byte = getenv("EDI_TEST_SERIES_BYTE");
    const char* replacement = getenv("EDI_TEST_SERIES_VALUE");
    offset = byte ? (off_t)strtoll(byte, NULL, 10) : -1;
    if (replacement) value = (unsigned char)strtol(replacement, NULL, 10);
}


int FAULT(mkdir)(const char* path, mode_t mode) {
    int (*real_mkdir)(const char*, mode_t) = CACHED_REAL(mkdir);
    const int result = real_mkdir(path, mode);
    const char* prefix = stage_prefix;
    if (result != 0 || !prefix || strncmp(path, prefix, strlen(prefix)) != 0) return result;

    // The app creates its stage after recording the source and before copying it.
    // The arm file names the exact regular file in this test's working project.
    const int armed = arm_path ? open(arm_path, O_RDONLY) : -1;
    if (armed < 0) return result;
    char source[PATH_MAX];
    const ssize_t length = read(armed, source, sizeof(source) - 1);
    close(armed);
    if (length <= 0) return result;
    source[length] = '\0';
    char* newline = strchr(source, '\n');
    if (newline) *newline = '\0';
    static atomic_flag injected = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&injected)) return result;

    const int fd = open(source, O_WRONLY | O_NOFOLLOW);
    struct stat status;
    if (fd >= 0 && fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && offset >= 0 && offset < status.st_size &&
        pwrite(fd, &value, 1, offset) == 1) {
        const struct timespec time = {status.st_mtime + 2, 0};
        const struct timespec times[2] = {time, time};
        if (futimens(fd, times) == 0) {
            const int receipt = receipt_path ? open(receipt_path, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
            if (receipt >= 0) {
                const struct iovec parts[] = {
                    fault_text(path), fault_text("\n"), fault_text(source), fault_text("\n")
                };
                (void)writev(receipt, parts, 4);
                close(receipt);
            }
        }
    }
    if (fd >= 0) close(fd);
    return result;
}

INTERPOSE(mkdir)
