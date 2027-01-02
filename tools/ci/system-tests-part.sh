#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# One part of the system tier, for CI's parallel system jobs:
#
#   pixi run system-tests-part <part> [<parts> [<tier>]]      part 1..parts, parts 3 by default
#
# The tier is `system` (the default: tests/system), `cif` (the two CIF matrices, the weekly-only group), `all`
# (both) or `builders` (the files that compile an app of their own, ci-shards.json `builders`). tools/ci/system_split.py gives whole files to the parts, so that each observer of the app is built once,
# balancing the parts by the recorded durations in $EDI_TEST_DURATIONS (default build/test-durations.json). A test with no
# recorded time counts as the average, so a new test needs no list kept by hand; with no file at
# all the parts are balanced by count. The CIF tier uses only the committed estimates so that
# a rerun selects the same cases. The run writes its own tests' durations to
# build/test-durations-<tier>-<part>.json, which CI keeps as an artifact and merges on main
# (tools/ci/merge_test_durations.py).
#
# The files of the `nightly-only` group in tests/test-groups.json are left out unless EDI_RUN_NIGHTLY_ONLY=true,
# which only the nightly schedule sets: they build an app of their own.
set -euo pipefail
part="${1:?usage: system-tests-part <part> [<parts>]}"
parts="${2:-3}"
tier="${3:-system}"
case "$part$parts" in *[!0-9]*) echo "system-tests-part: part and parts must be whole numbers" >&2; exit 2 ;; esac
[ "$part" -ge 1 ] && [ "$part" -le "$parts" ] || { echo "system-tests-part: part $part is not in 1..$parts" >&2; exit 2; }
mkdir -p build
recorded="${EDI_TEST_DURATIONS:-build/test-durations.json}"
own="build/test-durations-$tier-$part.json"
split_seconds="$own"
if [ "$tier" = cif ]; then
  recorded=""
  split_seconds=""
fi
if [ -f "$recorded" ]; then cp "$recorded" "$own"; else echo '{}' > "$own"; fi
files_of() {
  local paths
  paths="$(python -c 'import json, sys; sys.stdout.reconfigure(newline="\n"); print("\n".join(json.load(open("tests/test-groups.json"))["groups"][sys.argv[1]]["paths"]))' "$1")"
  [ -n "$paths" ] || { echo "system-tests-part: the $1 group names no files" >&2; exit 2; }
  printf '%s\n' "$paths"
}
matrices="$(files_of weekly-only)"
set --
case "$tier" in
  cif) while IFS= read -r path; do set -- "$@" "$path"; done <<< "$matrices" ;;
  all) set -- tests/system
    while IFS= read -r path; do case "$path" in tests/system/*) ;; *) set -- "$@" "$path" ;; esac; done <<< "$matrices" ;;
  system) set -- tests/system
    while IFS= read -r path; do set -- "$@" "--ignore=$path"; done <<< "$matrices" ;;
  builders) while IFS= read -r path; do set -- "$@" "$path"; done < <(python tools/ci/selector_files.py builders | tr -d '\r') ;;
  *) echo "system-tests-part: no tier $tier" >&2; exit 2 ;;
esac
if [ "${EDI_RUN_NIGHTLY_ONLY:-false}" != true ]; then
  nightly="$(files_of nightly-only)"
  while IFS= read -r path; do set -- "$@" "--ignore=$path"; done <<< "$nightly"
fi
# At night the Linux job `app builders` runs the files that compile an app: a build does not fit a system part.
if [ "$tier" = system ] && [ "${EDI_RUN_NIGHTLY_ONLY:-false}" = true ] && [ "$(uname)" = Linux ]; then
  while IFS= read -r ignore; do set -- "$@" "$ignore"; done < <(python tools/ci/selector_files.py --ignore builders | tr -d '\r')
fi
# The selector job runs the checks that need an instrumented app (tools/ci/selector-tests.sh).
while IFS= read -r ignore; do set -- "$@" "$ignore"; done < <(python tools/ci/selector_files.py --ignore | tr -d '\r')
# What no job can run, each with its reason in the group outside-ci; the report of a full run names it.
while IFS= read -r left; do set -- "$@" "$left"; done < <(python tools/ci/selector_files.py outside | tr -d '\r')
# Native app system cases run in group-app after its declared Qt build.
set -- "$@" --ignore=tests/system/app
# The licence checks run on the four staged surfaces, which the workflow's app and app-wasm jobs build and run them
# on; a system part has none of them.
set -- "$@" --ignore=tests/system/py/test_distribution_licences.py
# The app-wasm job runs both authored and generated survey cases after wasm-toolchain.
set -- "$@" --ignore=tests/system/py/test_survey_events.py
# tools/ci/core-tests.sh runs these with the core tests; here they would run a second time.
if [ "$tier" != cif ] && [ "$tier" != builders ]; then
  for path in $(grep '^command=(' tools/ci/core-tests.sh | grep -o 'tests/system/py/[a-z0-9_]*\.py'); do
    set -- "$@" "--ignore=$path"
  done
fi
if [ -n "${EDI_TEST_LIST:-}" ]; then  # the build job's list
  export EDI_OUTCOME_PART="$tier"
  exec python -m pytest -p tools.ci.outcomes -q "$@" --collect-only
fi
export EDI_OUTCOME_PART="$tier $part/$parts" EDI_SYSTEM_PART="$part/$parts" EDI_SYSTEM_SECONDS="$split_seconds"
if [ -n "${GITHUB_ACTIONS:-}" ]; then
  # Observers compile copies of the same app under pytest's folders: with relative paths the compiler cache
  # serves one copy's objects to the next. An app needs more room than the core cache's limit; nothing is saved.
  CCACHE_BASEDIR="$(python -c 'import os, tempfile; print(os.path.realpath(tempfile.gettempdir()))')"
  export CCACHE_BASEDIR CCACHE_NOHASHDIR=true CCACHE_MAXSIZE=4G
fi
# The Linux step ends at 85 minutes, before the job's own clock: the tests stop before that, so the part can say
# which of them it did not run.
if [ -n "${EDI_JOB_DEADLINE:-}" ] && [ "$tier" != builders ] && [ "$(uname)" = Linux ]; then
  step=$(($(date +%s) + 80 * 60))
  if [ "$EDI_JOB_DEADLINE" -gt "$step" ]; then export EDI_JOB_DEADLINE="$step"; fi
fi
exec python -m pytest -p tools.ci.outcomes -p tools.ci.system_split -q "$@" \
    --durations-path "$own" --store-durations
