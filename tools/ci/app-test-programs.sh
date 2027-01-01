#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Run the app's small native test programs (ADR-0147), each in a home of its own, so none reads another's settings.
# macOS runs the first alone.
# One that fails, or does not build, keeps none of the others from running; a line for each says how it ended.
# In CI the build job made them (tools/ci/app_test_artifact.py); a local run builds them beside the app.
set -uo pipefail
cd "$(dirname "$0")/../.."
programs=(edi_first_use_tests)
[ "$(uname)" = Darwin ] || programs+=(edi_time_left_tests edi_scan_refresh_tests edi_chart_hover_tests edi_chart_area_tests
          edi_linked_structure_calculation_tests edi_desktop_update_tests)
home="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/edi-app-programs.XXXXXX")"
trap 'rm -rf "$home"' EXIT
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
red=()
ended() {
  local name="$1" status="$2" began="$3"
  echo "app-test-programs: $([ "$status" -eq 0 ] && echo passed || echo "FAILED (exit $status)") $name, $((SECONDS - began)) s"
  [ "$status" -eq 0 ] || red+=("$name")
}
for name in "${programs[@]}"; do
  began=$SECONDS
  bash tools/ci/app-test-target.sh "$name" "app/$name" && mkdir -p "$home/$name" && HOME="$home/$name" "build/app/app/$name"
  ended "$name" $? "$began"
done
# A project of its own: two small files, which need no app build.
if [ "$(uname)" != Darwin ]; then
  began=$SECONDS
  cmake -S tests/fixtures/scan_line_updates -B build/scan-line-updates -G Ninja &&
    cmake --build build/scan-line-updates -j 4 && build/scan-line-updates/scan_line_updates
  ended scan_line_updates $? "$began"
fi
if [ "${#red[@]}" -gt 0 ]; then
  echo "app-test-programs: failed: ${red[*]}" >&2
  exit 1
fi
