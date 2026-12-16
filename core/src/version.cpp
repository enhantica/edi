// SPDX-License-Identifier: BSD-3-Clause
#include "edi/version.hpp"

namespace edi {

std::string core_version() {
#ifdef EDI_RELEASE_VERSION
    return EDI_RELEASE_VERSION;
#else
    return "0.0.0-dev";
#endif
}

}  // namespace edi
