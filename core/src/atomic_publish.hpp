// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <sys/syscall.h>
#include <linux/fs.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <stdio.h>
#include <unistd.h>
#endif
#if (defined(__linux__) || defined(__APPLE__)) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#endif
namespace edi::detail {
#if (defined(__linux__) || defined(__APPLE__)) && !defined(__EMSCRIPTEN__)
// Gives a file a name nothing has, on a file system whose rename cannot refuse an existing one (NFS, some FUSE): a
// second link refuses any existing name. A folder has no such way, so it is refused with ENOTSUP.
inline int publish_by_link(int sourceParent,const char* source,int targetParent,const char* target) noexcept {
    struct stat entry{};
    if(::fstatat(sourceParent,source,&entry,AT_SYMLINK_NOFOLLOW)!=0)return -1;
    if(S_ISDIR(entry.st_mode)) {
        errno=::fstatat(targetParent,target,&entry,AT_SYMLINK_NOFOLLOW)==0?EEXIST:ENOTSUP;
        return -1;
    }
    if(::linkat(sourceParent,source,targetParent,target,0)!=0)return -1;
    (void)::unlinkat(sourceParent,source,0);  // the file has its name; a first link left behind goes with the stage
    return 0;
}
#endif
// Shared native publication primitive (ADR-0057): fresh means no replacement;
// an existing owned-file exchange keeps its original caller's validation.
// Elsewhere it publishes nothing (-1), so the parameters go unused there.
inline int atomic_publish([[maybe_unused]] int sourceParent,[[maybe_unused]] const char* source,[[maybe_unused]] int targetParent,
                          [[maybe_unused]] const char* target,[[maybe_unused]] bool exchange) noexcept {
#if (defined(__linux__) && defined(SYS_renameat2) && !defined(__EMSCRIPTEN__)) || defined(__APPLE__)
#if defined(__linux__)
    const int moved=static_cast<int>(::syscall(SYS_renameat2,sourceParent,source,targetParent,target,exchange?RENAME_EXCHANGE:RENAME_NOREPLACE));
#else
    const int moved=::renameatx_np(sourceParent,source,targetParent,target,exchange?RENAME_SWAP:RENAME_EXCL);
#endif
    const bool unsupported=moved!=0 && (errno==EINVAL || errno==ENOSYS || errno==ENOTSUP);
    return unsupported && !exchange?publish_by_link(sourceParent,source,targetParent,target):moved;
#else
    return -1;
#endif
}
} // namespace edi::detail
