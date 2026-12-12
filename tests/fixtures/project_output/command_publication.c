#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fault_interpose.h"

static int ends_with(const char* path, const char* suffix) {
    const size_t length = strlen(path), tail = strlen(suffix);
    return length >= tail && strcmp(path + length - tail, suffix) == 0;
}

static void record(const char* phase) {
    const char* path = getenv("EDI_COMMAND_PUBLICATION_RECEIPT");
    FILE* out = fopen(path, "a");
    if (out) {
        fputs(phase, out);
        fclose(out);
    }
}

static int save_scan_prefix(const char* path) {
    FILE* in = fopen(path, "r");
    FILE* out = fopen(getenv("EDI_COMMAND_PUBLICATION_PREFIX"), "w");
    if (!in || !out) {
        if (in) fclose(in);
        if (out) fclose(out);
        return 0;
    }
    int byte;
    while ((byte = fgetc(in)) != EOF) fputc(byte, out);
    const int good = !ferror(in) && !ferror(out);
    fclose(in);
    return fclose(out) == 0 && good;
}

static void collide_after_row(const char* path) {
    static int fired = 0;
    const char* output = getenv("EDI_COMMAND_PUBLICATION_OUTPUT");
    if (fired || !output || !ends_with(path, "/analysis/results.csv")) return;
    fired = 1;
    if (!save_scan_prefix(path)) return;
    int (*move)(const char*, const char*) = REAL(rename);
    struct stat state;
    if (lstat(output, &state) == 0) {
        record("public project visible during scan\n");
        if (move(output, getenv("EDI_COMMAND_PUBLICATION_DISPLACED")) != 0)
            record("could not move the early project aside\n");
    } else if (errno == ENOENT) {
        record("public project absent during scan\n");
    }
    if (move(getenv("EDI_COMMAND_PUBLICATION_RIVAL"), output) == 0)
        record("rival arrived after first committed row\n");
}

int FAULT(rename)(const char* from, const char* to) {
    int (*original)(const char*, const char*) = REAL(rename);
    static int fired = 0;
    const char* second = getenv("EDI_COMMAND_PUBLICATION_SECOND");
    if (!fired && second && ends_with(to, second)) {
        fired = 1;
        record("second experiment replacement refused\n");
        errno = EACCES;
        return -1;
    }
    return original(from, to);
}

int FAULT(close)(int fd) {
    int (*original)(int) = REAL(close);
    char path[PATH_MAX] = {0};
    const int flags = fcntl(fd, F_GETFL);
    if (getenv("EDI_COMMAND_PUBLICATION_OUTPUT") && flags >= 0 &&
        (flags & O_ACCMODE) != O_RDONLY) {
#ifdef __APPLE__
        if (fcntl(fd, F_GETPATH, path) != 0) path[0] = 0;
#else
        char link[64];
        snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        if (readlink(link, path, sizeof path - 1) < 0) path[0] = 0;
#endif
    }
    const int result = original(fd);
    const int saved_errno = errno;
    if (result == 0 && path[0]) collide_after_row(path);
    errno = saved_errno;
    return result;
}

INTERPOSE(rename)
INTERPOSE(close)
