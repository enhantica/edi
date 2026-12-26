// SPDX-License-Identifier: BSD-3-Clause
// The doctest entry point for edi's C++ unit tier.
//
// Deliberately the ONLY translation unit that defines main: the tier's cases live in
// tests/unit/cpp/test_*.cpp and are compiled into the same `edi_tests` binary (see
// core/CMakeLists.txt). Keeping the entry point here — beside report_format_probe.cpp,
// the established home for implementation-lane-owned C++ test-side source — keeps it out
// of the repo-declared hidden surface (tests/hidden-surface.txt denies tests/unit/cpp/**),
// so the instrument and the cases it runs stay in separate lanes exactly as the Python
// hidden gates do.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

// With EDI_CPP_OUTCOMES, one line when a case starts and one when it ends, so a crash still leaves the outcomes of
// the cases before it. tools/ci/cpp_outcomes.py turns the lines into the part's record.
struct OutcomeListener : doctest::IReporter {
    std::FILE* out = nullptr;
    std::string name;
    std::chrono::steady_clock::time_point began;

    explicit OutcomeListener(const doctest::ContextOptions& options) {
#if defined(_WIN32)
        // MSVC marks getenv and fopen unsafe.
        char* path = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&path, &length, "EDI_CPP_OUTCOMES") == 0 && path != nullptr && !options.list_test_cases) {
            if (fopen_s(&out, path, "wb") != 0) out = nullptr;
        }
        std::free(path);
#else
        const char* path = std::getenv("EDI_CPP_OUTCOMES");
        if (path != nullptr && !options.list_test_cases) {
            out = std::fopen(path, "wb");
        }
#endif
    }
    void line(const std::string& text) const {
        if (out != nullptr) {
            std::fputs((text + "\n").c_str(), out);
            std::fflush(out);
        }
    }
    void report_query(const doctest::QueryData& /*data*/) override {}
    void test_run_start() override {}
    void test_run_end(const doctest::TestRunStats& /*stats*/) override {
        if (out != nullptr) {
            std::fclose(out);
            out = nullptr;
        }
    }
    void test_case_start(const doctest::TestCaseData& data) override {
        name = std::string(data.m_file.c_str()) + "\t" + data.m_name;
        began = std::chrono::steady_clock::now();
        line("start\t" + name);
    }
    void test_case_reenter(const doctest::TestCaseData& /*data*/) override {}
    void test_case_end(const doctest::CurrentTestCaseStats& stats) override {
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
        line((stats.testCaseSuccess ? "passed\t" : "failed\t") + name + "\t" + std::to_string(took.count()));
    }
    void test_case_exception(const doctest::TestCaseException& error) override {
        line(std::string("note\t") + error.error_string.c_str());
    }
    void subcase_start(const doctest::SubcaseSignature& /*signature*/) override {}
    void subcase_end() override {}
    void log_assert(const doctest::AssertData& data) override {
        if (data.m_failed) {
            line("note\t" + std::string(data.m_file) + ":" + std::to_string(data.m_line) + ": " + data.m_expr + " (" + data.m_decomp.c_str() + ")");
        }
    }
    void log_message(const doctest::MessageData& /*data*/) override {}
    void test_case_skipped(const doctest::TestCaseData& /*data*/) override {}
};

}  // namespace

DOCTEST_REGISTER_LISTENER("outcomes", 1, OutcomeListener);
