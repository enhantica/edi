// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_CORE_TESTS_EXAMPLE_COPY_HPP
#define EDI_CORE_TESTS_EXAMPLE_COPY_HPP

// A copy of an example project in a folder of its own, one for each run of a test and removed at its end.

#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

namespace edi_tests {

inline std::filesystem::path example(const std::string& name) {
    return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "docs" / "user" / "cli" / name / "project";
}

class ExampleCopy {
   public:
    explicit ExampleCopy(const std::string& name) {
        std::random_device random;
        do root_ = std::filesystem::temp_directory_path() / ("edi_core_" + std::to_string(random()) + std::to_string(random()));
        while (!std::filesystem::create_directory(root_));
        std::filesystem::copy(example(name), root_, std::filesystem::copy_options::recursive);
    }
    ~ExampleCopy() {
        std::error_code ignored;
        std::filesystem::remove_all(root_, ignored);
    }
    ExampleCopy(const ExampleCopy&) = delete;
    ExampleCopy& operator=(const ExampleCopy&) = delete;

    std::string root() const { return root_.string(); }
    std::string read(const std::string& file) const {
        std::ifstream in(root_ / file, std::ios::binary);
        if (!in) throw std::runtime_error("the test cannot read " + file);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }
    void write(const std::string& file, const std::string& text) const { std::ofstream(root_ / file, std::ios::binary) << text; }

   private:
    std::filesystem::path root_;
};

inline std::string replaced(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}

}  // namespace edi_tests

#endif
