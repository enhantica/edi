#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The nightly-only and weekly-only cohorts are declared once, alongside the other execution groups.
set -euo pipefail
# Actual publication/cache-permission workflows belong to system tier, and retain their
# original PR core-job execution even where the ordinary system shards do not run on PRs.
command=(python -m pytest -p tools.ci.outcomes tests/unit tests/integration tests/system/py/test_runtime_publication_reuse.py tests/system/py/test_phase_scan_parity.py tests/system/py/test_public_content_workflows.py tests/system/py/test_cylinder_size_fit.py tests/system/py/test_crystallite_shape_freedom.py tests/system/py/test_microstructure_switch.py --ignore=tests/integration/app -q)
# Top-level test files sit outside the tiers above, so each one is taken by its name here. A slow one goes into the
# nightly-only group, which a pull request leaves out below. Not on Windows: some make symlinks, which a runner
# there refuses without developer mode.
if [ "${RUNNER_OS:-}" != Windows ]; then
  command+=(tests/test_*.py tests/fixtures/magnetic_parent_settings/check_parent.py
    tests/fixtures/symmetry_mode_fitting/check_phase_profile_roundtrip.py)
fi
# A platform's group (EDI_CORE_GROUP) keeps only its Python files: a test runs on one platform unless it tests that
# platform's behaviour (ADR-0147).
if [ -n "${EDI_CORE_GROUP:-}" ]; then
  mapfile -t files < <(python -c 'import json, sys; sys.stdout.reconfigure(newline="\n"); print("\n".join(p for p in json.load(open("tests/test-groups.json"))["groups"][sys.argv[1]]["paths"] if p.endswith(".py") and "/app/" not in p))' "$EDI_CORE_GROUP" | tr -d '\r' | sed '/^$/d')
  # The group's app tests run in the app environment's own step.
  if [ "${#files[@]}" -eq 0 ]; then echo "core-tests: the $EDI_CORE_GROUP group has no core test file"; exit 0; fi
  command=("${command[@]:0:5}" "${files[@]}" -q)
fi
# These system tests apply to Windows alone, where the system tier does not run.
if [ "${RUNNER_OS:-}" = Windows ]; then command+=(tests/system/py/test_in_place_publication.py); fi
leave_out() {
  local paths
  paths="$(python -c 'import json, sys; sys.stdout.reconfigure(newline="\n"); print("\n".join(json.load(open("tests/test-groups.json"))["groups"][sys.argv[1]]["paths"]))' "$1")"
  [ -n "$paths" ] || { echo "core-tests: the $1 group names no files" >&2; exit 2; }
  # pytest runs a file named on its command line even when told to ignore it, so the name goes too.
  local argument kept=()
  for argument in "${command[@]}"; do
    if ! grep -qxF -e "$argument" <<< "$paths"; then kept+=("$argument"); fi
  done
  command=("${kept[@]}")
  while IFS= read -r path; do command+=("--ignore=$path"); done <<< "$paths"
}
if [ "${EDI_RUN_NIGHTLY_ONLY:-false}" != true ]; then leave_out nightly-only; fi
leave_out weekly-only  # the CIF matrices run in parts of their own (tools/ci/system-tests-part.sh)
# The selector job runs the checks that need an instrumented app (tools/ci/selector-tests.sh).
while IFS= read -r ignore; do command+=("$ignore"); done < <(python tools/ci/selector_files.py --ignore | tr -d '\r')
# One shard of CI's test jobs (EDI_TEST_SHARD=k/n, ADR-0121): pytest-split gives each test to exactly one shard,
# balanced by the committed per-PR runtime bank. A test with no measurement counts as the average. This run's
# timings remain downloadable from its shard, for comparison with the bank.
export EDI_OUTCOME_PART="core${EDI_TEST_SHARD:+ $EDI_TEST_SHARD}"
if [ -n "${EDI_TEST_LIST:-}" ]; then exec "${command[@]}" --collect-only; fi  # the build job's list
# A pull request's part that runs one long unit alone runs no core tests (tools/ci/ci_shard.py).
if [ "${EDI_TEST_SHARD:-}" = none ]; then echo "core-tests: this part runs no core tests"; exit 0; fi
if [ -n "${EDI_TEST_SHARD:-}" ]; then
  k="${EDI_TEST_SHARD%/*}" n="${EDI_TEST_SHARD#*/}"
  case "$k/$n" in *[!0-9/]* | /* | */) echo "core-tests: EDI_TEST_SHARD must be k/n, not $EDI_TEST_SHARD" >&2; exit 2 ;; esac
  mkdir -p build
  own="build/test-durations-core-$k.json"
  python tools/ci/core_durations.py "$own" "${command[@]:5}"
  command+=(--splits "$n" --group "$k" --splitting-algorithm least_duration --durations-path "$own" --store-durations)
fi
exec "${command[@]}" "$@"
