// SPDX-License-Identifier: BSD-3-Clause
#include "held_lock.hpp"

#if defined(_WIN32)
#include "../../core/src/windows_sdk.hpp"

std::shared_ptr<const void> held_lock(const std::filesystem::path& path) {
    const HANDLE file = CreateFileW(path.wstring().c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    const std::shared_ptr<const void> lock(file, [file](const void*) { CloseHandle(file); });
    OVERLAPPED at{};
    return LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at) ? lock : nullptr;
}
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

std::shared_ptr<const void> held_lock(const std::filesystem::path& path) {
    const int file = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0) return nullptr;
    const std::shared_ptr<const void> lock(new int(file), [](const int* held) {
        ::close(*held);
        delete held;
    });
    return ::flock(file, LOCK_EX | LOCK_NB) == 0 ? lock : nullptr;
}
#endif
