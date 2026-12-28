#ifndef EDI_OUTPUT_FAULT_INTERPOSE_H
#define EDI_OUTPUT_FAULT_INTERPOSE_H

#include <fcntl.h>
#include <stdlib.h>
#include <sys/uio.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef __cplusplus
#define FAULT_TYPE(expression) decltype(expression)
#else
#define FAULT_TYPE(expression) __typeof__(expression)
#endif

#ifdef __APPLE__
#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static struct { const void* replacement; const void* replacee; } _interpose_##_replacee \
        __attribute__((section("__DATA,__interpose"))) = {(const void*)(unsigned long)&_replacement, (const void*)(unsigned long)&_replacee};
#define FAULT(name) edi_output_fault_##name
#define DECLARE_REAL(name) static FAULT_TYPE(&name) const fault_real_##name = &name
#define LOAD_REAL(name) ((void)0)
#define INTERPOSE(name) DYLD_INTERPOSE(FAULT(name), name)
#else
#define FAULT(name) name
#define DECLARE_REAL(name) static FAULT_TYPE(&name) fault_real_##name
#ifdef __cplusplus
#define LOAD_REAL(name) (fault_real_##name = reinterpret_cast<decltype(fault_real_##name)>(dlsym(RTLD_NEXT, #name)))
#else
#define LOAD_REAL(name) (fault_real_##name = dlsym(RTLD_NEXT, #name))
#endif
#define INTERPOSE(name)
#endif

#define CACHED_REAL(name) fault_real_##name

static inline int fault_fileno(FILE* stream) {
#ifdef __APPLE__
    return stream->_file;
#else
    return fileno_unlocked(stream);
#endif
}

/* Settings belong to the fixture even if the application replaces its environment. */
static inline const char* fault_setting(const char* name) {
    const char* setting = getenv(name);
    if (!setting) return NULL;
    const size_t size = strlen(setting) + 1;
    char* copy = (char*)malloc(size);
    if (!copy) abort();
    memcpy(copy, setting, size);
    return copy;
}

/* Calls in the interposed path use no stdio or loader lookup. */
static inline size_t fault_unsigned(char* result, unsigned long long value) {
    char reversed[24];
    size_t count = 0;
    do {
        reversed[count++] = '0' + value % 10;
        value /= 10;
    } while (value);
    for (size_t i = 0; i < count; ++i) result[i] = reversed[count - i - 1];
    return count;
}

static inline int fault_descriptor_path(int fd, char* path, size_t capacity) {
#ifdef __APPLE__
    (void)capacity;
    return fcntl(fd, F_GETPATH, path) == 0;
#else
    if (fd < 0 || !capacity) return 0;
    char link[] = "/proc/self/fd/                        ";
    const size_t start = sizeof("/proc/self/fd/") - 1;
    link[start + fault_unsigned(link + start, (unsigned int)fd)] = '\0';
    const ssize_t size = readlink(link, path, capacity - 1);
    if (size < 0) return 0;
    path[size] = '\0';
    return 1;
#endif
}

static inline struct iovec fault_text(const char* text) {
    struct iovec part = {(void*)text, strlen(text)};
    return part;
}

static inline int fault_suffix(const char* actual, const char* prefix, const char* suffix) {
    const size_t length = strlen(prefix);
    return strncmp(actual, prefix, length) == 0 && strcmp(actual + length, suffix) == 0;
}

#endif
