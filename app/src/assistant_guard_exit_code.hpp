// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <algorithm>

namespace edi_app {

/// The code the guard exits with once the runtime has ended; assistant_guard_end reads it. It is the runtime's own code,
/// or 124 for one above that or below 0 (Windows has both): 125 and 127 say that the runtime did not start. A crash is
/// 128 + the signal, and 126 on Windows, which has no signals.
constexpr int assistant_guard_exit_code(int code, bool crashed, bool windows) {
    if (crashed) return windows ? 126 : 128 + std::min(code, 31);
    return code >= 0 && code <= 124 ? code : 124;
}

}  // namespace edi_app
