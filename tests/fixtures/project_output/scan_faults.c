#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "fault_interpose.h"

DECLARE_REAL(read);
DECLARE_REAL(fread);
DECLARE_REAL(unlink);
DECLARE_REAL(remove);
DECLARE_REAL(rename);
static const char* receipt_path;
static _Atomic int armed;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "Scan fault arming must be lock-free");
static const char* source_path;
static const char* short_read;
static const char* remove_path;
static const char* rename_path;

void edi_scan_fault_arm(void) {
    atomic_store_explicit(&armed, 1, memory_order_relaxed);
}

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(read);
    LOAD_REAL(fread);
    LOAD_REAL(unlink);
    LOAD_REAL(remove);
    LOAD_REAL(rename);
    receipt_path = fault_setting("SCAN_FAULT_RECEIPT");
    if (getenv("SCAN_FAULT_ARMED")) edi_scan_fault_arm();
    source_path = fault_setting("SCAN_FAULT_READ_PATH");
    short_read = fault_setting("SCAN_FAULT_PREFIX");
    remove_path = fault_setting("SCAN_FAULT_REMOVE_PATH");
    rename_path = fault_setting("SCAN_FAULT_RENAME_PATH");
}


static int matches(const char* path, const char* target) {
    return target && path && !strcmp(path, target);
}
static void receipt(const char* text) {
    const char* path = receipt_path;
    int fd = path ? open(path, O_CREAT | O_WRONLY | O_APPEND, 0600) : -1;
    if (fd >= 0) { write(fd, text, strlen(text)); close(fd); }
}
static int read_source(int fd) {
    if (!atomic_load_explicit(&armed, memory_order_relaxed)) return 0;
    char path[4096];
    return fault_descriptor_path(fd, path, sizeof(path)) && matches(path, source_path);
}
ssize_t FAULT(read)(int fd, void* buffer, size_t count) {
    ssize_t (*original)(int, void*, size_t) = CACHED_REAL(read);
    static atomic_flag prefix = ATOMIC_FLAG_INIT;
    if (read_source(fd)) {
        if (short_read && !atomic_flag_test_and_set(&prefix)) {
            receipt("source-prefix\n");
            return original(fd, buffer, count > 17 ? 17 : count);
        }
        receipt("source-read-failed\n");
        errno = EIO;
        return -1;
    }
    return original(fd, buffer, count);
}
size_t FAULT(fread)(void* buffer, size_t size, size_t count, FILE* stream) {
    size_t (*original)(void*, size_t, size_t, FILE*) = CACHED_REAL(fread);
    static atomic_flag prefix = ATOMIC_FLAG_INIT;
    if (!size || !count) return original(buffer, size, count, stream);
    if (read_source(fault_fileno(stream))) {
        if (short_read && !atomic_flag_test_and_set(&prefix)) {
            receipt("source-prefix\n");
            return original(buffer, size, count > 17 / size ? 17 / size : count, stream);
        }
        /* libc++ uses fread; glibc's stream error flag is set by a failed underlying read. */
        receipt("source-fread-failed\n");
        int saved = dup(fault_fileno(stream));
        close(fault_fileno(stream));
        size_t result = original(buffer, size, count, stream);
        dup2(saved, fault_fileno(stream)); close(saved);
        return result;
    }
    return original(buffer, size, count, stream);
}
int FAULT(unlink)(const char* path) {
    int (*original)(const char*) = CACHED_REAL(unlink);
    if (matches(path, remove_path)) { receipt("remove-refused\n"); errno = EACCES; return -1; }
    return original(path);
}
int FAULT(remove)(const char* path) {
    int (*original)(const char*) = CACHED_REAL(remove);
    if (matches(path, remove_path)) { receipt("remove-refused\n"); errno = EACCES; return -1; }
    return original(path);
}
int FAULT(rename)(const char* from, const char* to) {
    int (*original)(const char*, const char*) = CACHED_REAL(rename);
    if (matches(to, rename_path)) { receipt("rename-after-write-refused\n"); errno = EACCES; return -1; }
    return original(from, to);
}

INTERPOSE(read)
INTERPOSE(fread)
INTERPOSE(unlink)
INTERPOSE(remove)
INTERPOSE(rename)
