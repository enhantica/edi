#pragma once

#define EDI_TEST_FIXED_EXAMPLES_DIR "tests/fixtures/projects"

namespace test_example_roots {
inline constexpr char fixed[] = EDI_TEST_FIXED_EXAMPLES_DIR "/";
inline constexpr char live_cli[] = "docs/user/cli/";
inline constexpr char live_app[] = "app/examples/";
inline constexpr auto& archived_cli_prefix = live_cli;
}
