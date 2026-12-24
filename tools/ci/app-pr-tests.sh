#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The app tests of a pull request, in the job that builds the app (ADR-0147):
#
#   pixi run -e app --skip-deps bash tools/ci/app-pr-tests.sh
#
# The Qt Quick files of the `app-user-data` group in tests/test-groups.json, each in a process of its own and with a
# line of its own, then two small programs that need no app and build in seconds.
set -uo pipefail
cd "$(dirname "$0")/../.."
runner=build/app/app/edi_app_tests
[ -x "$runner" ] || { echo "app-pr-tests: $runner is not built" >&2; exit 1; }
# Settings and recent projects of an earlier run on this machine must not reach a test.
home="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/edi-app-home.XXXXXX")"
trap 'rm -rf "$home"' EXIT
export QT_QPA_PLATFORM=offscreen QTEST_FUNCTION_TIMEOUT="${QTEST_FUNCTION_TIMEOUT:-120000}"
red=()
HOME="$home" EDI_APP_GROUP=app-user-data python3 tools/ci/qt_tier.py "$runner" || red+=(app-user-data)
program() {
  local name="$1"
  if HOME="$home" "$2"; then
    echo "app-pr-tests: passed $name"
  else
    echo "app-pr-tests: FAILED $name"
    red+=("$name")
  fi
}
if cmake --build build/app --target edi_time_left_tests -j 4; then
  program edi_time_left_tests build/app/app/edi_time_left_tests
else
  red+=("edi_time_left_tests, which did not build")
fi
if cmake -S tests/fixtures/scan_line_updates -B build/scan-line-updates -G Ninja &&
  cmake --build build/scan-line-updates -j 4; then
  program scan_line_updates build/scan-line-updates/scan_line_updates
else
  red+=("scan_line_updates, which did not build")
fi
if [ "${#red[@]}" -gt 0 ]; then
  printf 'app-pr-tests: failed: %s\n' "${red[@]}" >&2
  exit 1
fi
