// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <clocale>

namespace edi_app {

// Making the Qt application object switches the C library to the user's language (on Linux, and on macOS when started
// from a terminal). The core and the engine read and write numbers and dates through that library, with a decimal point
// and English month names, so every program of edi calls this right after it makes the object (ADR-0144). The character
// type stays the user's: texts and file names are UTF-8.
inline void use_neutral_formats() {
    std::setlocale(LC_NUMERIC, "C");
    std::setlocale(LC_TIME, "C");
}

}  // namespace edi_app
