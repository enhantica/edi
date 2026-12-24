// SPDX-License-Identifier: BSD-3-Clause
// Where the command line reads the lessons without --source.
#include <doctest/doctest.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "edi/online_fetch.hpp"

namespace {
// An empty value reads as none, and on Windows removes the variable.
void set_variable(const std::string& value) {
#if defined(_WIN32)
    _putenv_s("EDI_TUTORIALS", value.c_str());
#else
    setenv("EDI_TUTORIALS", value.c_str(), 1);
#endif
}
// Puts back what the caller's environment held, so that no other case sees a value of this one.
struct Restored {
    std::string was = [] {
        const char* held = std::getenv("EDI_TUTORIALS");
        return std::string(held == nullptr ? "" : held);
    }();
    Restored() = default;
    Restored(const Restored&) = delete;
    Restored& operator=(const Restored&) = delete;
    ~Restored() { set_variable(was); }
};
std::vector<std::string> lessons(const std::string& source) {
    return edi::online::sources_for(source, "EDI_TUTORIALS",
                                    {edi::online::default_tutorials_source()});
}
}  // namespace

TEST_CASE(
    "the lessons are read from the website unless a source or EDI_TUTORIALS names another place") {
    using Places = std::vector<std::string>;
    const Restored restored;
    INFO(
        "the lessons' address is the public website's; the variable comes before it, and a source "
        "before both");
    set_variable("");
    CHECK(lessons("") == Places{"https://easydiffraction.org/tutorials/lessons"});
    set_variable("https://example.org/lessons");
    CHECK(lessons("") == Places{"https://example.org/lessons"});
    CHECK(lessons("folder") == Places{"folder"});
}
