// SPDX-License-Identifier: BSD-3-Clause
// How the lifetime guard tells the app the way an assistant ended: a start that failed (127) or
// was refused (125) is never the code of an assistant that ran. Needs no Qt, so it runs on every
// platform for both kinds of code.
#include <doctest/doctest.h>

#include <initializer_list>

#include "../../../app/src/assistant_guard_exit_code.hpp"

using edi_app::assistant_guard_exit_code;

TEST_CASE("the guard passes an assistant's own exit code on") {
    for (const bool windows : {false, true}) {
        CAPTURE(windows);
        CHECK_MESSAGE(assistant_guard_exit_code(0, false, windows) == 0,
                      "A normal end is passed on as 0");
        CHECK_MESSAGE(assistant_guard_exit_code(3, false, windows) == 3,
                      "The assistant's own code is passed on as it is");
        CHECK_MESSAGE(assistant_guard_exit_code(124, false, windows) == 124,
                      "The highest code of an assistant is passed on as it is");
        // The guard's own codes stay its own.
        for (const int code : {125, 126, 127, 255})
            CHECK_MESSAGE(assistant_guard_exit_code(code, false, windows) == 124,
                          "A code the guard keeps for itself is passed on as 124");
    }
    // Windows codes have 32 bits: exit(-1), and 0xE0434352, which a .NET program leaves after an
    // unhandled exception.
    CHECK_MESSAGE(assistant_guard_exit_code(-1, false, true) == 124,
                  "A negative Windows code is passed on as 124");
    CHECK_MESSAGE(assistant_guard_exit_code(static_cast<int>(0xE0434352u), false, true) == 124,
                  "The Windows code of an unhandled exception is passed on as 124");
    CHECK_MESSAGE(assistant_guard_exit_code(1000, false, true) == 124,
                  "A large Windows code is passed on as 124");
}

TEST_CASE("the guard tells a crash from a failed or refused start") {
    CHECK_MESSAGE(
        assistant_guard_exit_code(9, true, false) == 137,
        "A killed assistant gives 128 and the signal, as a shell reports it");  // SIGKILL
    CHECK_MESSAGE(
        assistant_guard_exit_code(11, true, false) == 139,
        "A crashed assistant gives 128 and the signal, as a shell reports it");  // SIGSEGV
    // Access violation, missing DLL, and the code QProcess::kill leaves.
    for (const unsigned code : {0xC0000005u, 0xC0000135u, 0xF291u})
        CHECK_MESSAGE(assistant_guard_exit_code(static_cast<int>(code), true, true) == 126,
                      "A crashed or stopped assistant gives 126 on Windows, which has no signals");
}
