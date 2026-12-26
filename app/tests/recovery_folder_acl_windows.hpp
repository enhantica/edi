// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_TEST_RECOVERY_FOLDER_ACL_HPP
#define EDI_TEST_RECOVERY_FOLDER_ACL_HPP

#include <string>

namespace edi_app {

class RecoveryFolderAcl {
   public:
    RecoveryFolderAcl() = default;
    RecoveryFolderAcl(const RecoveryFolderAcl&) = delete;
    RecoveryFolderAcl& operator=(const RecoveryFolderAcl&) = delete;
    ~RecoveryFolderAcl();

    bool restrictFolder(std::wstring folder);
    bool restore(std::wstring folder);

   private:
    void* originalAcl_ = nullptr;
    void* originalSecurity_ = nullptr;
};

}  // namespace edi_app

#endif
