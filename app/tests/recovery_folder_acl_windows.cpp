// SPDX-License-Identifier: BSD-3-Clause
#include "recovery_folder_acl_windows.hpp"

#include <aclapi.h>

#include <memory>

#include "../../core/src/windows_sdk.hpp"

namespace edi_app {

namespace {

// A process that bash starts on a build machine holds the rights to back up and restore files, and
// with them it moves a folder into one that denies it. The app of a user has neither.
bool giveUpFileRights() {
    HANDLE opened = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &opened) ==
        0) {
        return false;
    }
    const std::unique_ptr<void, decltype(&CloseHandle)> token(opened, &CloseHandle);
    for (const wchar_t* right : {L"SeRestorePrivilege", L"SeBackupPrivilege"}) {
        TOKEN_PRIVILEGES off{};
        off.PrivilegeCount = 1;
        if (LookupPrivilegeValueW(nullptr, right, &off.Privileges[0].Luid) == 0 ||
            AdjustTokenPrivileges(token.get(), FALSE, &off, 0, nullptr, nullptr) == 0) {
            return false;
        }
    }
    return true;
}

}  // namespace

RecoveryFolderAcl::~RecoveryFolderAcl() {
    if (originalSecurity_ != nullptr) {
        LocalFree(originalSecurity_);
    }
}

bool RecoveryFolderAcl::restrictFolder(std::wstring folder) {
    if (!giveUpFileRights()) {
        return false;
    }
    PACL originalAcl = nullptr;
    PSECURITY_DESCRIPTOR originalSecurity = nullptr;
    if (GetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                              nullptr, &originalAcl, nullptr,
                              &originalSecurity) != ERROR_SUCCESS) {
        return false;
    }
    std::unique_ptr<void, decltype(&LocalFree)> savedSecurity(originalSecurity, &LocalFree);

    DWORD sidSize = SECURITY_MAX_SID_SIZE;
    alignas(DWORD) BYTE everyone[SECURITY_MAX_SID_SIZE];
    if (!CreateWellKnownSid(WinWorldSid, nullptr, everyone, &sidSize)) {
        return false;
    }
    EXPLICIT_ACCESSW deny{};
    deny.grfAccessPermissions = FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_DELETE_CHILD;
    deny.grfAccessMode = DENY_ACCESS;
    deny.grfInheritance = NO_INHERITANCE;
    BuildTrusteeWithSidW(&deny.Trustee, everyone);
    PACL deniedAcl = nullptr;
    if (SetEntriesInAclW(1, &deny, originalAcl, &deniedAcl) != ERROR_SUCCESS) {
        return false;
    }
    const std::unique_ptr<void, decltype(&LocalFree)> appliedAcl(deniedAcl, &LocalFree);
    if (SetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                              nullptr, deniedAcl, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    originalAcl_ = originalAcl;
    originalSecurity_ = savedSecurity.release();
    return true;
}

bool RecoveryFolderAcl::restore(std::wstring folder) {
    if (SetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                              nullptr, static_cast<PACL>(originalAcl_),
                              nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LocalFree(originalSecurity_);
    originalSecurity_ = nullptr;
    originalAcl_ = nullptr;
    return true;
}

}  // namespace edi_app
