// SPDX-License-Identifier: BSD-3-Clause
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#include "../project_output/fault_interpose.h"

DECLARE_REAL(write);
DECLARE_REAL(writev);
DECLARE_REAL(close);
DECLARE_REAL(fclose);
DECLARE_REAL(rename);

struct report_fault {
    struct report_fault* previous;
    char* directory;
    char* descriptor_directory;
    char* kind;
    char* log;
};

/* The runner may rearm from its main thread while a worker is writing. Publish whole,
 * immutable snapshots and retain them until the process exits, including cleared ones. */
static _Atomic(const struct report_fault*) active;
static struct report_fault* configurations;
_Static_assert(ATOMIC_POINTER_LOCK_FREE == 2, "Report fault dispatch must be lock-free");

void edi_report_fault_configure(const char* directory, const char* kind, const char* log) {
    if (!directory || !kind) {
        atomic_store_explicit(&active, NULL, memory_order_release);
        return;
    }
    struct report_fault* next = malloc(sizeof(*next));
    if (!next) abort();
    *next = (struct report_fault){
        .previous = configurations,
        .directory = strdup(directory),
        // F_GETPATH and /proc/self/fd see the native path even through a /var or other parent alias.
        .descriptor_directory = realpath(directory, NULL),
        .kind = strdup(kind),
        .log = log ? strdup(log) : NULL,
    };
    if (!next->directory || !next->kind || (log && !next->log)) abort();
    configurations = next;
    atomic_store_explicit(&active, next, memory_order_release);
}

__attribute__((constructor)) static void load_report_faults(void) {
    LOAD_REAL(write);
    LOAD_REAL(writev);
    LOAD_REAL(close);
    LOAD_REAL(fclose);
    LOAD_REAL(rename);
    edi_report_fault_configure(getenv("EDI_REPORT_FAULT_DIR"), getenv("EDI_REPORT_FAULT_KIND"),
                               getenv("EDI_REPORT_FAULT_LOG"));
}

static void receipt(const struct report_fault* fault, const char* event, const char* path) {
    if (!fault->log) return;
    int fd = open(fault->log, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0) return;
    const struct iovec pieces[] = {
        fault_text(event), fault_text(" "), fault_text(path), fault_text("\n"),
    };
    CACHED_REAL(writev)(fd, pieces, 4);
    CACHED_REAL(close)(fd);
}
static int write_set_file(const char* path, const char* directory, const char* name) {
    const char* slash = strrchr(directory, '/');
    if (!slash) return 0;
    const size_t size = (size_t)(slash - directory);
    const char marker[] = "/.crysta-write-";
    if (strncmp(path, directory, size) || strncmp(path + size, marker, sizeof(marker) - 1)) return 0;
    const char* leaf = strchr(path + size + sizeof(marker) - 1, '/');
    return leaf && !strcmp(leaf + 1, name);
}
/* HTML, CIF and report settings share the same staged filename. Match the settings record. */
static int settings_bytes(const char* bytes, size_t size) {
    const char tag[] = "_report.html ";
    for (size_t offset = 0; offset + sizeof(tag) - 1 <= size; ++offset) {
        if ((offset == 0 || bytes[offset - 1] == '\n') &&
            !memcmp(bytes + offset, tag, sizeof(tag) - 1)) return 1;
    }
    return 0;
}
static int staged_settings(const char* path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    char bytes[512];
    ssize_t size = read(fd, bytes, sizeof(bytes));
    CACHED_REAL(close)(fd);
    return size > 0 && settings_bytes(bytes, (size_t)size);
}
static int target(const struct report_fault* fault, int fd, char* path, const void* buffer, size_t size) {
    const char* directory = fault->descriptor_directory ? fault->descriptor_directory : fault->directory;
    const char* kind = fault->kind;
    if (!strcmp(kind, "settings") || !strcmp(kind, "scan-rename") || !strcmp(kind, "scan-clear") ||
        !fault_descriptor_path(fd, path, PATH_MAX)) return 0;
    if (!strcmp(kind, "settings-write") || !strcmp(kind, "settings-close")) {
        if (!write_set_file(path, directory, "new-0")) return 0;
        if (!strcmp(kind, "settings-write")) return size && settings_bytes(buffer, size);
        return size == 0 && staged_settings(path);
    }
    if (!strcmp(kind, "tutorial-files") || !strcmp(kind, "tutorial-files-rival")) {
        const size_t size = strlen(directory);
        const char* leaf = strrchr(path, '/');
        return !strncmp(path, directory, size) && path[size] == '/' && leaf &&
               (!strcmp(leaf, "/lbco.cif") || !strcmp(leaf, "/moved.cif")) &&
               fault->log && access(fault->log, F_OK) == 0;
    }
    const int pdf = !strcmp(kind, "pdf");
    /* The shared stage is beside reports/. Only its content identifies the format. */
    if ((pdf || !strcmp(kind, "html")) && write_set_file(path, directory, "new-0")) {
        if (pdf) return size >= 4 && !memcmp(buffer, "%PDF", 4);
        const char tag[] = "<!doctype html";
        if (size < sizeof(tag) - 1) return 0;
        const unsigned char* text = buffer;
        for (size_t i = 0; i < sizeof(tag) - 1; ++i) {
            unsigned char character = text[i];
            if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
            if (character != tag[i]) return 0;
        }
        return 1;
    }
    if (strncmp(path, directory, strlen(directory)) || path[strlen(directory)] != '/') return 0;
    const char* base = path + strlen(directory) + 1;
    if (pdf) return strstr(base, ".pdf") != NULL || (size >= 4 && !memcmp(buffer, "%PDF", 4));
    return !strstr(base, "report.edi") && !strstr(base, ".pdf") && !strstr(base, ".cif");
}
static int first_tutorial_prefix(const struct report_fault* fault) {
    if (strncmp(fault->kind, "tutorial-files", sizeof("tutorial-files") - 1)) return 1;
    struct stat log;
    return stat(fault->log, &log) == 0 && log.st_size == 0;
}

static void observed_prefix(const struct report_fault* fault, const char* path) {
    receipt(fault, "write-after-open", path);
    if (strcmp(fault->kind, "tutorial-files-rival")) return;
    // Another program moves the in-flight file aside and gives its own file the original name.
    const char* root = fault->descriptor_directory;
    char moved[PATH_MAX], rival[PATH_MAX];
    const int m = snprintf(moved, sizeof(moved), "%s/moved.cif", root);
    const int r = snprintf(rival, sizeof(rival), "%s/lbco.cif", root);
    if (m < 0 || (size_t)m >= sizeof(moved) || r < 0 || (size_t)r >= sizeof(rival) ||
        CACHED_REAL(rename)(path, moved)) abort();
    static const char foreign[] = "another program's bytes\n";
    const int fd = open(rival, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0 || CACHED_REAL(write)(fd, foreign, sizeof(foreign) - 1) != sizeof(foreign) - 1 ||
        CACHED_REAL(close)(fd)) abort();
    receipt(fault, "rival-file-created", rival);
}

ssize_t FAULT(write)(int fd, const void* buffer, size_t size) {
    const struct report_fault* fault = atomic_load_explicit(&active, memory_order_acquire);
    const int entered_errno = errno;
    char path[PATH_MAX];
    if (fault && size && target(fault, fd, path, buffer, size)) {
        if (first_tutorial_prefix(fault) &&
            CACHED_REAL(write)(fd, buffer, size < 64 ? size : 64) > 0)
            observed_prefix(fault, path);
        errno = ENOSPC;
        return -1;
    }
    errno = entered_errno;
    return CACHED_REAL(write)(fd, buffer, size);
}
ssize_t FAULT(writev)(int fd, const struct iovec* vectors, int count) {
    const struct report_fault* fault = atomic_load_explicit(&active, memory_order_acquire);
    const int entered_errno = errno;
    char path[PATH_MAX];
    if (fault && count > 0 && target(fault, fd, path, vectors[0].iov_base, vectors[0].iov_len)) {
        const size_t size = vectors[0].iov_len;
        if (first_tutorial_prefix(fault) &&
            CACHED_REAL(write)(fd, vectors[0].iov_base, size < 64 ? size : 64) > 0)
            observed_prefix(fault, path);
        errno = ENOSPC;
        return -1;
    }
    errno = entered_errno;
    return CACHED_REAL(writev)(fd, vectors, count);
}
int FAULT(close)(int fd) {
    const struct report_fault* fault = atomic_load_explicit(&active, memory_order_acquire);
    const int entered_errno = errno;
    char path[PATH_MAX];
    if (fault && !strcmp(fault->kind, "settings-close") && target(fault, fd, path, "", 0)) {
        int result = CACHED_REAL(close)(fd);
        if (result != 0) return result;
        receipt(fault, "close-after-write", path);
        errno = EIO;
        return -1;
    }
    errno = entered_errno;
    return CACHED_REAL(close)(fd);
}
int FAULT(fclose)(FILE* stream) {
    const struct report_fault* fault = atomic_load_explicit(&active, memory_order_acquire);
    const int entered_errno = errno;
    char path[PATH_MAX];
    if (fault && !strcmp(fault->kind, "settings-close") && target(fault, fault_fileno(stream), path, "", 0)) {
        int result = CACHED_REAL(fclose)(stream);
        if (result != 0) return result;
        receipt(fault, "close-after-write", path);
        errno = EIO;
        return EOF;
    }
    errno = entered_errno;
    return CACHED_REAL(fclose)(stream);
}
/* Both module placements and the retained multi-file staging route reach rename. */
static int scan_temporary(const char* from, const char* to, const char* directory) {
    size_t n = strlen(directory);
    if (strncmp(to, directory, n) || to[n] != '/') return 0;
    const char* leaf = to + n + 1;
    if (!*leaf || strchr(leaf, '/')) return 0;
    if (write_set_file(from, directory, "new-0")) return 1;
    if (fault_suffix(from, to, ".edi-staged") || fault_suffix(from, to, ".tmp")) return 1;
    const char* slash = strrchr(directory, '/');
    if (!slash) return 0;
    const size_t parent = (size_t)(slash - directory);
    return !strncmp(from, directory, parent) && !strncmp(from + parent, "/.", 2) &&
           fault_suffix(from + parent + 2, leaf, ".tmp");
}
int FAULT(rename)(const char* from, const char* to) {
    const struct report_fault* fault = atomic_load_explicit(&active, memory_order_acquire);
    if (!fault) return CACHED_REAL(rename)(from, to);
    const char* directory = fault->directory;
    const char* kind = fault->kind;
    if (!strcmp(kind, "settings") &&
        !strncmp(to, directory, strlen(directory)) && !strcmp(to + strlen(directory), "/report.edi")) {
        receipt(fault, "settings-rename", to);
        errno = EACCES;
        return -1;
    }
    if (!strcmp(kind, "scan-rename") &&
        scan_temporary(from, to, directory)) {
        receipt(fault, "scan-rename-after-write", to);
        errno = EACCES;
        return -1;
    }
    if (!strcmp(kind, "scan-clear") &&
        !strncmp(from, directory, strlen(directory)) &&
        !strcmp(from + strlen(directory), "/results-provenance.csv") &&
        write_set_file(to, directory, "old-1")) {
        receipt(fault, "scan-clear-after-first-removal", from);
        errno = EACCES;
        return -1;
    }
    return CACHED_REAL(rename)(from, to);
}

INTERPOSE(write)
INTERPOSE(writev)
INTERPOSE(close)
INTERPOSE(fclose)
INTERPOSE(rename)
