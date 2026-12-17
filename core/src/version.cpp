// SPDX-License-Identifier: BSD-3-Clause
#include "edi/version.hpp"

#include <cstdlib>

namespace edi {

std::string core_version() {
#if defined(EDI_RELEASE_VERSION)
    return EDI_RELEASE_VERSION;
#elif defined(__EMSCRIPTEN__)
    // A web app is published as a release after it is built, so its page passes the release (app/web/index.html).
    return web_version(std::getenv("EDI_RELEASE_VERSION"), std::getenv("EDI_RELEASE_COMMIT"));
#else
    return "0.0.0-dev";
#endif
}

std::string web_version(const char* release, const char* release_commit) {
    const std::string commit = build_commit();
    if (release != nullptr && *release != '\0' && release_commit != nullptr && commit == release_commit) {
        return release;
    }
    return "dev+" + commit.substr(0, 7);
}

}  // namespace edi
