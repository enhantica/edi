#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fault_interpose.h"

DECLARE_REAL(link);
DECLARE_REAL(unlink);
static const char* selected_source;
static const char* sentinel_path;
static const char* alias_kind;
static const char* receipt_path;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(link);
    LOAD_REAL(unlink);
    selected_source = fault_setting("STAGING_LINK_SOURCE");
    sentinel_path = fault_setting("STAGING_LINK_SENTINEL");
    alias_kind = fault_setting("STAGING_LINK_ALIAS");
    receipt_path = fault_setting("STAGING_LINK_RECEIPT");
}


int FAULT(link)(const char* from, const char* to) {
    static atomic_flag injected = ATOMIC_FLAG_INIT;
    int (*real_link)(const char*, const char*) = CACHED_REAL(link);
    int (*real_unlink)(const char*) = CACHED_REAL(unlink);
    const char* selected = selected_source;
    if (selected && strcmp(from, selected) == 0 && !atomic_flag_test_and_set(&injected)) {
        const char* sentinel = sentinel_path;
        const char* alias = alias_kind;
        int planted = alias && strcmp(alias, "symbolic") == 0 ? symlink(sentinel, to)
                                                              : real_link(sentinel, to);
        char parent[PATH_MAX];
        const char* slash = strrchr(to, '/');
        int locked = -1;
        if (slash && (size_t)(slash - to) < sizeof(parent)) {
            memcpy(parent, to, slash - to);
            parent[slash - to] = 0;
            locked = chmod(parent, 0555);
        }
        int denied = planted == 0 && locked == 0 && real_unlink(to) < 0 &&
                     (errno == EACCES || errno == EPERM);
        int receipt = open(receipt_path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (receipt >= 0) {
            write(receipt, "link-fallback\n", 14);
            if (denied) write(receipt, "removal-denied\n", 15);
            close(receipt);
        }
        errno = EXDEV;
        return -1;
    }
    return real_link(from, to);
}

INTERPOSE(link)
