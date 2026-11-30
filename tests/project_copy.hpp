#pragma once

#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace test_support {

// A file-backed fit can publish beside the input project. Give each test process its own copy.
class ProjectCopy {
   public:
    explicit ProjectCopy(const std::filesystem::path& source) : path_(claim_directory()) {
        try {
            std::filesystem::copy(source, path_, std::filesystem::copy_options::recursive);
        } catch (...) {
            remove();
            throw;
        }
    }

    ProjectCopy(const ProjectCopy&) = delete;
    ProjectCopy& operator=(const ProjectCopy&) = delete;

    ~ProjectCopy() { remove(); }

    const std::filesystem::path& path() const { return path_; }

   private:
    static std::filesystem::path claim_directory() {
        const auto temporary = std::filesystem::temp_directory_path();
        std::random_device random;
        for (int attempt = 0; attempt < 32; ++attempt) {
            const auto path = temporary / ("crysta-fit-test-" + std::to_string(random()));
            if (std::filesystem::create_directory(path)) {
                return path;
            }
        }
        throw std::runtime_error("cannot create a temporary fit project");
    }

    void remove() const {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    std::filesystem::path path_;
};

}  // namespace test_support
