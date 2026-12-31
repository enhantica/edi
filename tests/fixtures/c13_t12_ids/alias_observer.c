/*  create-new witness: supply a real hard-link alias at the entity write boundary.
 * The alias is made by the filesystem, not by a product name classifier.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdatomic.h>
#include "../project_output/fault_interpose.h"

DECLARE_REAL(open);
DECLARE_REAL(open64);
DECLARE_REAL(fopen);
DECLARE_REAL(fopen64);
static const char* marker_path;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(open);
    LOAD_REAL(open64);
    LOAD_REAL(fopen);
    LOAD_REAL(fopen64);
    marker_path = fault_setting("C13_T12_ALIAS_MARKER");
}


static void inject(const char* path, int writing) {
    static atomic_flag entered = ATOMIC_FLAG_INIT;
    const char* marker = marker_path;
    const char suffix[] = "/experiments/second.edi";
    if (!writing || !marker || !path) return;
    const size_t size = strlen(path), tail = strlen(suffix);
    if (size < tail || strcmp(path + size - tail, suffix)) return;
    char source[4096];
    if (size + 16 >= sizeof(source)) return;
    if (atomic_flag_test_and_set(&entered)) return;
    memcpy(source, path, size - tail);
    strcpy(source + size - tail, "/experiments/experiment.edi");
    if (link(source, path) == 0) {
        struct stat first, second;
        if (stat(source, &first) == 0 && stat(path, &second) == 0 &&
            first.st_dev == second.st_dev && first.st_ino == second.st_ino) {
            const int out = CACHED_REAL(open)(marker, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (out >= 0) {
                const char text[] = "platform-equivalent hard-link obtained\n";
                (void)write(out, text, sizeof(text) - 1);
                close(out);
            }
        }
    }
    atomic_flag_clear(&entered);
}

int open(const char* path, int flags, ...) {
    int (*real_open)(const char*, int, ...) = CACHED_REAL(open);
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    inject(path, flags & (O_WRONLY | O_RDWR));
    return real_open(path, flags, mode);
}
int open64(const char* path, int flags, ...) {
    int (*real_open)(const char*, int, ...) = CACHED_REAL(open64);
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    inject(path, flags & (O_WRONLY | O_RDWR));
    return real_open(path, flags, mode);
}
FILE* fopen(const char* path, const char* mode) {
    FILE* (*real_fopen)(const char*, const char*) = CACHED_REAL(fopen);
    inject(path, strchr(mode, 'w') != NULL || strchr(mode, 'a') != NULL);
    return real_fopen(path, mode);
}
FILE* fopen64(const char* path, const char* mode) {
    FILE* (*real_fopen)(const char*, const char*) = CACHED_REAL(fopen64);
    inject(path, strchr(mode, 'w') != NULL || strchr(mode, 'a') != NULL);
    return real_fopen(path, mode);
}
