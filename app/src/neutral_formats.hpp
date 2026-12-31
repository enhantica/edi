// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <clocale>

namespace edi_app {

// Qt switches the C library to the user's language when it makes the application object, so every program of edi calls
// this right after it (ADR-0144).
inline void use_neutral_formats() {
    std::setlocale(LC_NUMERIC, "C");
    std::setlocale(LC_TIME, "C");
}

}  // namespace edi_app
