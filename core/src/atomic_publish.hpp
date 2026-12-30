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
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#endif
namespace edi::detail {
#if (defined(__linux__) || defined(__APPLE__)) && !defined(__EMSCRIPTEN__)
// Whether a refused rename or link means that the file system has none, not that this one failed.
inline bool not_supported(int code) noexcept {
    return code==EINVAL || code==ENOSYS || code==ENOTSUP || code==EOPNOTSUPP;
}
// Takes the name with an empty entry, which refuses any existing one, then renames the source over that entry. A folder
// goes only over an empty folder, and a file only while the entry is still the empty one made here. On a failure only
// that entry is removed.
inline int publish_over_own_entry(int sourceParent,const char* source,int targetParent,const char* target,bool folder) noexcept {
    struct stat made{};
    bool known=false;
    if(folder) {
        if(::mkdirat(targetParent,target,0700)!=0)return -1;
        known=::fstatat(targetParent,target,&made,AT_SYMLINK_NOFOLLOW)==0;
    } else {
        const int entry=::openat(targetParent,target,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        if(entry<0)return -1;
        known=::fstat(entry,&made)==0;
        ::close(entry);
    }
    const auto own=[&] {
        struct stat now{};
        return known && ::fstatat(targetParent,target,&now,AT_SYMLINK_NOFOLLOW)==0 && now.st_dev==made.st_dev &&
               now.st_ino==made.st_ino && (folder?S_ISDIR(now.st_mode):S_ISREG(now.st_mode) && now.st_size==0);
    };
    int code=EEXIST;
    if(own()) {
        if(::renameat(sourceParent,source,targetParent,target)==0)return 0;
        if(errno!=ENOTEMPTY && errno!=ENOTDIR && errno!=EISDIR)code=errno;
        if(own())(void)::unlinkat(targetParent,target,folder?AT_REMOVEDIR:0);  // refuses a folder that holds something
    }
    errno=code;
    return -1;
}
// Gives a file or folder a name nothing has, on a file system whose rename cannot refuse an existing one: a file as a
// second link (NFS, some FUSE), a folder, or a file where there are no links (exFAT, FAT32 and SMB on macOS), over an
// entry of its own.
inline int publish_without_exclusive_rename(int sourceParent,const char* source,int targetParent,const char* target) noexcept {
    struct stat entry{};
    if(::fstatat(sourceParent,source,&entry,AT_SYMLINK_NOFOLLOW)!=0)return -1;
    const bool folder=S_ISDIR(entry.st_mode);
    if(!folder) {
        if(::linkat(sourceParent,source,targetParent,target,0)==0) {
            (void)::unlinkat(sourceParent,source,0);  // the file has its name; a first link left behind goes with the stage
            return 0;
        }
        if(errno!=EPERM && !not_supported(errno))return -1;  // EPERM: how Linux says that a drive has no links
    }
    return publish_over_own_entry(sourceParent,source,targetParent,target,folder);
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
    return moved!=0 && !exchange && not_supported(errno)?publish_without_exclusive_rename(sourceParent,source,targetParent,target):moved;
#else
    return -1;
#endif
}
} // namespace edi::detail
