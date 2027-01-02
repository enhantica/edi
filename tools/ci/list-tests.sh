#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The build job's list of the tests this run must report on its platform (ADR-0147), one JSON line a test:
#
#   list-tests.sh <file>
#
# Each group is listed by the script that runs it, so the two cannot select different tests. The file appears only when
# every group could be listed; without it Report fails. The job gives APP_PLATFORM, MODE (full, fast or core), CADENCE
# (pr or night), SYSTEM_TIERS (none, system, or all with the CIF matrices), APP_TIERS when the app's own tests run,
# EDI_APP_GROUP when only one group of them does, and for the fast route FAST_CORE and FAST_LESSONS.
set -euo pipefail
cd "$(dirname "$0")/../.."
target="$1"
work=build/test-list
rm -rf "$work" "$target"
mkdir -p "$work"
export EDI_OUTCOME_PLATFORM="$APP_PLATFORM" EDI_TEST_LIST="$work/list.jsonl"
unset EDI_TEST_SHARD
: > "$EDI_TEST_LIST"
if [ "$CADENCE" = night ]; then export EDI_RUN_NIGHTLY_ONLY=true; fi
run() { pixi run --skip-deps "$@"; }
# A cohort listed here runs on this platform (tools/ci/test-cohorts.json).
cohort() { python3 tools/ci/test_cohorts.py "$APP_PLATFORM" "$1"; }

if [ "$APP_PLATFORM" = WebAssembly ]; then
  files=(tests/system/py/test_survey_events.py)
  if [ "$CADENCE" = night ]; then
    files+=(tests/system/py/test_e04_t11_wasm_fit.py tests/system/py/test_e04_t11_wasm_delivery.py
      tests/system/py/test_web_multithread_loader.py)
  fi
  # The browser's build job has no native extension, which the fit policy plugin imports; listing needs no policy.
  EDI_OUTCOME_PART=browser run python -m pytest -p tools.ci.outcomes -p no:tools.testing.fit_policy "${files[@]}" \
    -q --collect-only
  python3 tools/ci/outcomes.py checks "$CADENCE" "$EDI_TEST_LIST"
else
  if [ "$MODE" != fast ] || [ "${FAST_CORE:-}" = true ]; then
    suffix=''
    if [ "$APP_PLATFORM" = Windows ]; then suffix=.exe; fi
    for tier in unit integration; do
      binary=build/ci/core/edi_tests$suffix
      if [ "$tier" = integration ]; then binary=build/ci/core/edi_integration_tests$suffix; fi
      if [ -x "$binary" ]; then run python tools/ci/cpp_outcomes.py list "$binary" "cpp $tier" "$EDI_TEST_LIST"; fi
    done
    run core-tests
    if [ "$MODE" = fast ] && [ "$APP_PLATFORM" = Linux ]; then run bash tools/ci/rank-tests.sh; fi
  fi
  if cohort lessons && { [ "$MODE" = full ] || [ "${FAST_LESSONS:-}" = true ]; }; then
    run python tools/docs/lesson_cli.py "$work" --list "$EDI_TEST_LIST"
  fi
  if [ "$MODE" = full ] && [ "$APP_PLATFORM" = Windows ]; then
    python3 tools/ci/windows_app_cases.py --cases tests/windows-app-cases.txt --list "$EDI_TEST_LIST"
  elif [ "$MODE" = full ]; then
    # Listed under the names the system and CIF jobs record: `all` is both.
    tiers="${SYSTEM_TIERS:-system}"
    if [ "$tiers" = all ]; then tiers='system cif'; fi
    if [ "$tiers" = none ]; then tiers=''; fi
    # At night the files that compile an app have a job of their own.
    if [ "${EDI_RUN_NIGHTLY_ONLY:-false}" = true ] && [ -n "$tiers" ]; then tiers="$tiers builders"; fi
    for tier in $tiers; do
      if cohort "$tier"; then run bash tools/ci/system-tests-part.sh 1 1 "$tier"; fi
    done
  fi
  # The files the selector job runs with its own app builds; every other route and part leaves them out.
  if [ "$MODE" = full ] && cohort selector; then
    selector=()  # a Mac's own Bash has no mapfile
    while IFS= read -r file; do selector+=("$file"); done < <(python3 tools/ci/selector_files.py | tr -d '\r')
    EDI_OUTCOME_PART=selector run python -m pytest -p tools.ci.outcomes "${selector[@]}" -q --collect-only
  fi
  # The verification notebooks, which their own job makes from these sources and runs.
  if [ "$MODE" = full ] && cohort notebooks; then
    run jupytext docs/dev/verification/*.py --from py:percent --to ipynb --quiet
    EDI_OUTCOME_PART=notebooks run python -m pytest -p tools.ci.outcomes --nbmake docs/dev/verification -q --collect-only
    rm -f docs/dev/verification/*.ipynb
  fi
  # The night's performance job compares the times it measured itself.
  if [ "$MODE" = full ] && [ "$APP_PLATFORM" = Linux ] && [ "$CADENCE" = night ]; then
    performance=()
    while IFS= read -r file; do performance+=("$file"); done < <(python3 tools/ci/selector_files.py performance | tr -d '\r')
    EDI_OUTCOME_PART=performance run python -m pytest -p tools.ci.outcomes "${performance[@]}" -q --collect-only
  fi
  if [ "${APP_TIERS:-}" = true ]; then
    app=(tests/integration/app tests/system/app)
    if [ -n "${EDI_APP_GROUP:-}" ]; then
      names="$(python3 tools/ci/qt_tier.py --python-files)"
      app=()
      while IFS= read -r file; do app+=("$file"); done <<< "$names"
    fi
    long_nodes="$(python3 tools/ci/ci_shard.py long-app-nodes)"
    while IFS= read -r node; do app+=("--deselect=$node"); done <<< "$long_nodes"
    EDI_OUTCOME_PART=app pixi run -e app --skip-deps python -m pytest -p tools.ci.outcomes "${app[@]}" -q --collect-only
    long_nodes="$(python3 tools/ci/ci_shard.py long-app-nodes "$APP_PLATFORM" "$CADENCE")"
    if [ -n "$long_nodes" ]; then
      long_app=()
      while IFS= read -r node; do long_app+=("$node"); done <<< "$long_nodes"
      EDI_OUTCOME_PART=app-long pixi run -e app --skip-deps python -m pytest -p tools.ci.outcomes "${long_app[@]}" -q --collect-only
    fi
    python3 tools/ci/qt_tier.py build/app/app/edi_app_tests --list "$EDI_TEST_LIST"
    # The parts of the demo (app-ui-test), which the night's shard plan hands out.
    if [ "$MODE" = full ] && [ "$APP_PLATFORM" = Linux ] && [ "$CADENCE" = night ]; then
      python3 tools/ci/outcomes.py demo-parts "$EDI_TEST_LIST"
    fi
  fi
fi
# A pull request that changes only the app, the command line or notes lists no test. Any other empty list is a fault.
if [ ! -s "$EDI_TEST_LIST" ] && [ "$MODE" = fast ] && [ "${FAST_CORE:-}" != true ] && [ "${FAST_LESSONS:-}" != true ]; then
  echo '{"none": "this route lists no tests"}' > "$EDI_TEST_LIST"
fi
mkdir -p "$(dirname "$target")"
mv "$EDI_TEST_LIST" "$target"
echo "list-tests: $(wc -l < "$target") tests on $APP_PLATFORM"
