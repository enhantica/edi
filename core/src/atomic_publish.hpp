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
// Gives `source` a name nothing has, on a file system whose rename cannot refuse an existing one (NFS, some FUSE). A
// folder takes the name as an empty folder first: a rename replaces that one only while it is empty. A file gets the
// name as a second link, which refuses any existing name.
inline int publish_by_claim(int sourceParent,const char* source,int targetParent,const char* target) noexcept {
    struct stat entry{};
    if(::fstatat(sourceParent,source,&entry,AT_SYMLINK_NOFOLLOW)!=0)return -1;
    if(!S_ISDIR(entry.st_mode)) {
        if(::linkat(sourceParent,source,targetParent,target,0)!=0)return -1;
        (void)::unlinkat(sourceParent,source,0);  // the file has its name; a first link left behind goes with the stage
        return 0;
    }
    struct stat claim{};
    if(::mkdirat(targetParent,target,S_IRWXU)!=0 || ::fstatat(targetParent,target,&claim,AT_SYMLINK_NOFOLLOW)!=0)return -1;
    // The name may have gone to another program's folder meanwhile: only the claimed one is replaced or removed.
    const auto ours=[&] {
        struct stat now{};
        return ::fstatat(targetParent,target,&now,AT_SYMLINK_NOFOLLOW)==0 && now.st_dev==claim.st_dev && now.st_ino==claim.st_ino;
    };
    const bool held=ours();
    if(held && ::renameat(sourceParent,source,targetParent,target)==0)return 0;
    const int why=held?errno:EEXIST;
    if(ours())(void)::unlinkat(targetParent,target,AT_REMOVEDIR);  // only while it is empty
    errno=why;
    return -1;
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
    return unsupported && !exchange?publish_by_claim(sourceParent,source,targetParent,target):moved;
#else
    return -1;
#endif
}
} // namespace edi::detail
