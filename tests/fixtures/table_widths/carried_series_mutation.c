// SPDX-License-Identifier: BSD-3-Clause
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../project_output/fault_interpose.h"

int FAULT(mkdir)(const char* path, mode_t mode) {
    int (*real_mkdir)(const char*, mode_t) = REAL(mkdir);
    const int result = real_mkdir(path, mode);
    const char* prefix = getenv("EDI_TEST_SERIES_STAGE_PREFIX");
    if (result != 0 || !prefix || strncmp(path, prefix, strlen(prefix)) != 0) return result;

    // The app creates its stage after recording the source and before copying it.
    // The arm file names the exact regular file in this test's working project.
    FILE* armed = fopen(getenv("EDI_TEST_SERIES_ARM"), "r");
    if (!armed) return result;
    char* source = NULL;
    size_t capacity = 0;
    const ssize_t length = getline(&source, &capacity, armed);
    fclose(armed);
    static atomic_flag injected = ATOMIC_FLAG_INIT;
    if (length <= 0 || atomic_flag_test_and_set(&injected)) {
        free(source);
        return result;
    }
    if (source[length - 1] == '\n') source[length - 1] = '\0';

    const off_t offset = (off_t)strtoll(getenv("EDI_TEST_SERIES_BYTE"), NULL, 10);
    const unsigned char value = (unsigned char)strtol(getenv("EDI_TEST_SERIES_VALUE"), NULL, 10);
    const int fd = open(source, O_WRONLY | O_NOFOLLOW);
    struct stat status;
    if (fd >= 0 && fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && offset >= 0 && offset < status.st_size &&
        pwrite(fd, &value, 1, offset) == 1) {
        const struct timespec time = {status.st_mtime + 2, 0};
        const struct timespec times[2] = {time, time};
        if (futimens(fd, times) == 0) {
            FILE* receipt = fopen(getenv("EDI_TEST_SERIES_RECEIPT"), "w");
            if (receipt) {
                fprintf(receipt, "%s\n%s\n", path, source);
                fclose(receipt);
            }
        }
    }
    if (fd >= 0) close(fd);
    free(source);
    return result;
}

INTERPOSE(mkdir)
