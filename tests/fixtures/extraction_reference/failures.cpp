// SPDX-License-Identifier: BSD-3-Clause
// Linux GNU stream ABI and POSIX/stdio operation faults; no downloader code is linked.
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <ios>
#include <limits.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../project_output/fault_interpose.h"

namespace {
static_assert(std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<void*>::is_always_lock_free);
std::atomic<bool> hit{false};

const char* trace_path;
const char* owned_root;
const char* requested_failure;

// A filebuf can only be used by one caller at a time. Slots are published after
// copying the path and recycled after close. The bounded table is independent
// of the allocator and refuses to silently lose a qualifying stream.
struct Stream {
    std::atomic<void*> owner{nullptr};
    char path[PATH_MAX];
};
Stream streams[16];
char reserved;
Stream* find_stream(void* owner) {
    for (auto& slot : streams)
        if (slot.owner.load(std::memory_order_acquire) == owner) return &slot;
    return nullptr;
}
void remember_stream(void* owner, const char* path) {
    for (auto& slot : streams) {
        void* empty = nullptr;
        if (!slot.owner.compare_exchange_strong(empty, &reserved)) continue;
        std::strcpy(slot.path, path);
        slot.owner.store(owner, std::memory_order_release);
        return;
    }
    _exit(74);
}

template<class... Parts> void record(Parts... parts) {
    if (!trace_path) _exit(71);
    const int output = static_cast<int>(::syscall(SYS_openat, AT_FDCWD, trace_path,
        O_WRONLY | O_CREAT | O_APPEND, 0600));
    if (output < 0) _exit(72);
    const struct iovec line[] = {fault_text(parts)..., fault_text("\n")};
    (void)::writev(output, line, sizeof(line) / sizeof(*line));
    ::syscall(SYS_close, output);
}
bool below_root(const char* path) {
    if (!owned_root) return false;
    const size_t length = std::strlen(owned_root);
    return std::strncmp(path, owned_root, length) == 0 && path[length] == '/';
}
bool owned(const char* path) {
    if (!path || !below_root(path)) return false;
    const char* leaf = std::strrchr(path, '/');
    return leaf && std::strcmp(leaf, "/project.edi") == 0;
}
void created(int directory, const char* name) {
    if (!owned_root) return;
    const int entered_errno = errno;
    const int fd = static_cast<int>(::syscall(SYS_openat, directory, name, O_PATH | O_CLOEXEC, 0));
    if (fd >= 0) {
        char path[PATH_MAX];
        struct stat facts{};
        if (fault_descriptor_path(fd, path, sizeof(path)) && below_root(path) && ::fstat(fd, &facts) == 0) {
            char mode[24], uid[24];
            mode[fault_unsigned(mode, facts.st_mode & 0777)] = '\0';
            uid[fault_unsigned(uid, facts.st_uid)] = '\0';
            record("stage|", path, "|", mode, "|", uid);
        }
        ::syscall(SYS_close, fd);
    }
    errno = entered_errno;
}
void opened(int descriptor) {
    if (!owned_root) return;
    const int entered_errno = errno;
    char path[PATH_MAX];
    if (fault_descriptor_path(descriptor, path, sizeof(path)) && owned(path))
        record("opened|", path);
    errno = entered_errno;
}
bool fail(const char* path, const char* mode, const char* channel) {
    if (!requested_failure || std::strcmp(mode, requested_failure) || !owned(path) ||
        hit.exchange(true)) return false;
    record(mode, " ", channel, " ", path);
    errno = EIO;
    return true;
}
bool fail(int descriptor, const char* mode, const char* channel) {
    if (!requested_failure || std::strcmp(mode, requested_failure)) return false;
    const int entered_errno = errno;
    char path[PATH_MAX];
    if (fault_descriptor_path(descriptor, path, sizeof(path)) && fail(path, mode, channel))
        return true;
    errno = entered_errno;
    return false;
}
bool fail(Stream* stream, const char* mode, const char* channel) {
    return stream && fail(stream->path, mode, channel);
}

template<class Function> Function next(const char* name) {
    auto result = reinterpret_cast<Function>(::dlsym(RTLD_NEXT, name));
    if (!result) _exit(73);
    return result;
}

void*(*real_stream_open)(void*, const char*, std::ios_base::openmode);
int(*real_stream_sync)(void*);
void*(*real_stream_close)(void*);
long(*real_stream_write)(void*, const char*, long);
ssize_t(*real_write)(int, const void*, size_t);
size_t(*real_fwrite)(const void*, size_t, size_t, FILE*);
int(*real_fflush)(FILE*);
int(*real_fsync)(int);
int(*real_close)(int);
int(*real_fclose)(FILE*);
int(*real_mkdir)(const char*, mode_t);
char*(*real_mkdtemp)(char*);
int(*real_mkdirat)(int, const char*, mode_t);
FILE*(*real_fopen)(const char*, const char*);
FILE*(*real_fopen64)(const char*, const char*);
int(*real_open)(const char*, int, ...);
int(*real_open64)(const char*, int, ...);
int(*real_openat)(int, const char*, int, ...);
int(*real_openat64)(int, const char*, int, ...);

__attribute__((constructor)) void load_fixture() {
    real_stream_open = next<decltype(real_stream_open)>("_ZNSt13basic_filebufIcSt11char_traitsIcEE4openEPKcSt13_Ios_Openmode");
    real_stream_sync = next<decltype(real_stream_sync)>("_ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv");
    real_stream_close = next<decltype(real_stream_close)>("_ZNSt13basic_filebufIcSt11char_traitsIcEE5closeEv");
    real_stream_write = next<decltype(real_stream_write)>("_ZNSt13basic_filebufIcSt11char_traitsIcEE6xsputnEPKcl");
    real_write = next<decltype(real_write)>("write");
    real_fwrite = next<decltype(real_fwrite)>("fwrite");
    real_fflush = next<decltype(real_fflush)>("fflush");
    real_fsync = next<decltype(real_fsync)>("fsync");
    real_close = next<decltype(real_close)>("close");
    real_fclose = next<decltype(real_fclose)>("fclose");
    real_mkdir = next<decltype(real_mkdir)>("mkdir");
    real_mkdtemp = next<decltype(real_mkdtemp)>("mkdtemp");
    real_mkdirat = next<decltype(real_mkdirat)>("mkdirat");
    real_fopen = next<decltype(real_fopen)>("fopen");
    real_fopen64 = next<decltype(real_fopen64)>("fopen64");
    real_open = next<decltype(real_open)>("open");
    real_open64 = next<decltype(real_open64)>("open64");
    real_openat = next<decltype(real_openat)>("openat");
    real_openat64 = next<decltype(real_openat64)>("openat64");
    trace_path = fault_setting("EDI_REFERENCE_IO_TRACE");
    owned_root = fault_setting("EDI_REFERENCE_IO_ROOT");
    requested_failure = fault_setting("EDI_REFERENCE_IO_FAILURE");
}
}

// These public libstdc++ filebuf operations are declared by the installed C++ headers.
// Explicit this pointers express the Linux GNU member-call ABI only in this test shim.
extern "C" void* stream_open(void*, const char*, std::ios_base::openmode)
    asm("_ZNSt13basic_filebufIcSt11char_traitsIcEE4openEPKcSt13_Ios_Openmode");
extern "C" void* stream_open(void* stream, const char* path, std::ios_base::openmode mode) {
    void* result = real_stream_open(stream, path, mode);
    if (result && (mode & std::ios_base::out) && owned(path)) {
        remember_stream(stream, path);
        record("opened|", path);
    }
    return result;
}
extern "C" int stream_sync(void*) asm("_ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv");
extern "C" int stream_sync(void* stream) {
    if (fail(find_stream(stream), "flush", "filebuf.sync")) return -1;
    return real_stream_sync(stream);
}
extern "C" void* stream_close(void*) asm("_ZNSt13basic_filebufIcSt11char_traitsIcEE5closeEv");
extern "C" void* stream_close(void* stream) {
    auto* slot = find_stream(stream);
    const bool refusal = fail(slot, "close", "filebuf.close");
    void* result = real_stream_close(stream);
    if (slot) slot->owner.store(nullptr, std::memory_order_release);
    return refusal ? nullptr : result;
}
extern "C" long stream_write(void*, const char*, long)
    asm("_ZNSt13basic_filebufIcSt11char_traitsIcEE6xsputnEPKcl");
extern "C" long stream_write(void* stream, const char* data, long size) {
    if (fail(find_stream(stream), "write", "filebuf.xsputn")) return 0;
    return real_stream_write(stream, data, size);
}
extern "C" ssize_t write(int fd, const void* data, size_t size) {
    if (fail(fd, "write", "write")) return -1;
    return real_write(fd, data, size);
}
extern "C" size_t fwrite(const void* data, size_t size, size_t count, FILE* file) {
    if (fail(fault_fileno(file), "write", "fwrite")) return 0;
    return real_fwrite(data, size, count, file);
}
extern "C" int fflush(FILE* file) {
    if (file && fail(fault_fileno(file), "flush", "fflush")) return EOF;
    return real_fflush(file);
}
extern "C" int fsync(int fd) {
    if (fail(fd, "flush", "fsync")) return -1;
    return real_fsync(fd);
}
extern "C" int close(int fd) {
    const bool refusal = fail(fd, "close", "close");
    const int result = real_close(fd);
    return refusal ? -1 : result;
}
extern "C" int fclose(FILE* file) {
    const auto path = fault_fileno(file);
    const bool delayed_flush = fail(path, "flush", "fclose.flush");
    const bool refusal = fail(path, "close", "fclose");
    const int result = real_fclose(file);
    return refusal || delayed_flush ? EOF : result;
}
extern "C" int mkdir(const char* path, mode_t mode) noexcept {
    const int result = real_mkdir(path, mode);
    if (result == 0) created(AT_FDCWD, path);
    return result;
}
extern "C" char* mkdtemp(char* pattern) noexcept {
    char* result = real_mkdtemp(pattern);
    if (result) created(AT_FDCWD, result);
    return result;
}
extern "C" int directory_at(int, const char*, mode_t) asm("mkdirat");
extern "C" int directory_at(int directory, const char* path, mode_t mode) {
    const int result = real_mkdirat(directory, path, mode);
    if (result == 0) created(directory, path);
    return result;
}
extern "C" FILE* stdio_open(const char*, const char*) asm("fopen");
extern "C" FILE* stdio_open(const char* path, const char* mode) {
    FILE* result = real_fopen(path, mode);
    if (result && std::strpbrk(mode, "wa+")) opened(fault_fileno(result));
    return result;
}
extern "C" FILE* stdio_open64(const char*, const char*) asm("fopen64");
extern "C" FILE* stdio_open64(const char* path, const char* mode) {
    FILE* result = real_fopen64(path, mode);
    if (result && std::strpbrk(mode, "wa+")) opened(fault_fileno(result));
    return result;
}
extern "C" int descriptor_open(const char*, int, ...) asm("open");
extern "C" int descriptor_open(const char* path, int flags, ...) {
    mode_t mode = 0;
    if ((flags & O_CREAT) || ((flags & O_TMPFILE) == O_TMPFILE)) {
        va_list args;va_start(args, flags);mode=va_arg(args, mode_t);va_end(args);
    }
    const int result = real_open(path, flags, mode);
    if (result >= 0 && (flags & (O_WRONLY | O_RDWR))) opened(result);
    return result;
}
extern "C" int descriptor_open64(const char*, int, ...) asm("open64");
extern "C" int descriptor_open64(const char* path, int flags, ...) {
    mode_t mode = 0;
    if ((flags & O_CREAT) || ((flags & O_TMPFILE) == O_TMPFILE)) {
        va_list args;va_start(args, flags);mode=va_arg(args, mode_t);va_end(args);
    }
    const int result = real_open64(path, flags, mode);
    if (result >= 0 && (flags & (O_WRONLY | O_RDWR))) opened(result);
    return result;
}
extern "C" int descriptor_openat(int, const char*, int, ...) asm("openat");
extern "C" int descriptor_openat(int directory, const char* path, int flags, ...) {
    mode_t mode = 0;
    if ((flags & O_CREAT) || ((flags & O_TMPFILE) == O_TMPFILE)) {
        va_list args;va_start(args, flags);mode=va_arg(args, mode_t);va_end(args);
    }
    const int result = real_openat(directory, path, flags, mode);
    if (result >= 0 && (flags & (O_WRONLY | O_RDWR))) opened(result);
    return result;
}
extern "C" int descriptor_openat64(int, const char*, int, ...) asm("openat64");
extern "C" int descriptor_openat64(int directory, const char* path, int flags, ...) {
    mode_t mode = 0;
    if ((flags & O_CREAT) || ((flags & O_TMPFILE) == O_TMPFILE)) {
        va_list args;va_start(args, flags);mode=va_arg(args, mode_t);va_end(args);
    }
    const int result = real_openat64(directory, path, flags, mode);
    if (result >= 0 && (flags & (O_WRONLY | O_RDWR))) opened(result);
    return result;
}
