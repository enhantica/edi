// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_ENVIRONMENT_HPP
#define EDI_ENVIRONMENT_HPP

#include <cstdlib>
#include <memory>
#include <string>

namespace edi::detail {

/// The environment variable `name`, empty when it is not set.
inline std::string environment(const char* name) {
#if defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) return {};
    const std::unique_ptr<char, decltype(&std::free)> held(value, &std::free);
    return value;
#else
    const char* const value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
#endif
}

}  // namespace edi::detail

#endif
