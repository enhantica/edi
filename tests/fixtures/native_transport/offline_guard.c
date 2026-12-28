// SPDX-License-Identifier: BSD-3-Clause
// Process-local loader substitution and a separate network refusal backstop.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include "../project_output/fault_interpose.h"

DECLARE_REAL(dlopen);
DECLARE_REAL(socket);
DECLARE_REAL(connect);
static const char* loader_trace;
static const char* network_trace;
static const char* missing_curl;
static const char* curl_library;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(dlopen);
    LOAD_REAL(socket);
    LOAD_REAL(connect);
    loader_trace = fault_setting("EDI_REFERENCE_LOADER_TRACE");
    network_trace = fault_setting("EDI_REFERENCE_NETWORK_TRACE");
    missing_curl = fault_setting("EDI_REFERENCE_MISSING_CURL");
    curl_library = fault_setting("EDI_REFERENCE_CURL_LIBRARY");
}


int recorded_guard_ready(void) { return 6193; }
static void record(const char *name, const char *path) {
    const int fd = path ? open(path, O_WRONLY | O_CREAT | O_APPEND, 0666) : -1;
    if (fd >= 0) {
        const struct iovec parts[] = {fault_text(name), fault_text("\n")};
        (void)writev(fd, parts, 2);
        close(fd);
    }
}
void *dlopen(const char *name, int flags) {
    void *(*actual)(const char *, int) = CACHED_REAL(dlopen);
    if (name && strstr(name, "libcurl")) {
        record(name, loader_trace);
        if (missing_curl) return NULL;
        const char *replacement = curl_library;
        return replacement ? actual(replacement, flags) : NULL;
    }
    return actual(name, flags);
}
int socket(int domain, int type, int protocol) {
    if (domain == AF_INET || domain == AF_INET6) {
        record("socket", network_trace);
        errno = EPERM;
        return -1;
    }
    int (*actual)(int, int, int) = CACHED_REAL(socket);
    return actual(domain, type, protocol);
}
int connect(int descriptor, const struct sockaddr *address, socklen_t length) {
    if (address && (address->sa_family == AF_INET || address->sa_family == AF_INET6)) {
        record("connect", network_trace);
        errno = EPERM;
        return -1;
    }
    int (*actual)(int, const struct sockaddr *, socklen_t) = CACHED_REAL(connect);
    return actual(descriptor, address, length);
}
int getaddrinfo(const char *name, const char *service, const struct addrinfo *hints,
                struct addrinfo **result) {
    (void)name; (void)service; (void)hints; (void)result;
    record("getaddrinfo", network_trace);
    return EAI_FAIL;
}
