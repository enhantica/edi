// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FILE_LOCK_HPP
#define EDI_FILE_LOCK_HPP

#include <filesystem>

#if defined(_WIN32)
#include "windows_sdk.hpp"
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace edi::detail {

// A lock of the operating system on a file, which ends with the process that holds it, however that ends.
// take_lock: exclusive and at once, or kNoLock when another process holds it.
#if defined(_WIN32)
using LockHandle = HANDLE;
inline const LockHandle kNoLock = INVALID_HANDLE_VALUE;
inline LockHandle open_lock_file(const std::filesystem::path& path) {
    return CreateFileW(path.wstring().c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}
inline LockHandle lock_file(const std::filesystem::path& path, DWORD flags, bool* busy = nullptr) {
    const HANDLE file = open_lock_file(path);
    if (file == INVALID_HANDLE_VALUE) return kNoLock;
    OVERLAPPED at{};
    if (!LockFileEx(file, flags, 0, 1, 0, &at)) {
        const DWORD why = GetLastError();
        if (busy != nullptr) *busy = why == ERROR_LOCK_VIOLATION || why == ERROR_IO_PENDING;
        CloseHandle(file);
        return kNoLock;
    }
    return file;
}
inline LockHandle take_lock(const std::filesystem::path& path) {
    return lock_file(path, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY);
}
inline LockHandle try_hold(const std::filesystem::path& path, bool& busy) { return lock_file(path, LOCKFILE_FAIL_IMMEDIATELY, &busy); }
inline void drop_lock(LockHandle lock) { CloseHandle(lock); }
#else
using LockHandle = int;
inline const LockHandle kNoLock = -1;
inline LockHandle lock_file(const std::filesystem::path& path, int operation, bool* busy = nullptr) {
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return kNoLock;
    if (::flock(fd, operation) != 0) {
        if (busy != nullptr) *busy = errno == EWOULDBLOCK || errno == EINTR;
        ::close(fd);
        return kNoLock;
    }
    return fd;
}
inline LockHandle take_lock(const std::filesystem::path& path) { return lock_file(path, LOCK_EX | LOCK_NB); }
inline LockHandle try_hold(const std::filesystem::path& path, bool& busy) { return lock_file(path, LOCK_SH | LOCK_NB, &busy); }
inline void drop_lock(LockHandle lock) { ::close(lock); }
#endif

}  // namespace edi::detail

#endif
