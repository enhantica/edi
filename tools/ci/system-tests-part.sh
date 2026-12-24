#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# One part of the system tier, for CI's parallel system jobs:
#
#   pixi run system-tests-part <part> [<parts> [<tier>]]      part 1..parts, parts 3 by default
#
# The tier is `system` (the default: tests/system), `cif` (the two CIF matrices, the weekly-only group) or `all`
# (both). tools/ci/system_split.py gives whole files to the parts, so that each observer of the app is built once,
# balancing the parts by the recorded durations in $EDI_TEST_DURATIONS (default build/test-durations.json). A test with no
# recorded time counts as the average, so a new test needs no list kept by hand; with no file at
# all the parts are balanced by count. The run writes its own tests' durations to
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
  *) echo "system-tests-part: no tier $tier" >&2; exit 2 ;;
esac
if [ "${EDI_RUN_NIGHTLY_ONLY:-false}" != true ]; then
  nightly="$(files_of nightly-only)"
  while IFS= read -r path; do set -- "$@" "--ignore=$path"; done <<< "$nightly"
fi
# The selector job runs the checks that need an instrumented app (tools/ci/selector-tests.sh).
while IFS= read -r ignore; do set -- "$@" "$ignore"; done < <(python tools/ci/selector_files.py --ignore | tr -d '\r')
# Native app system cases run in group-app after its declared Qt build.
set -- "$@" --ignore=tests/system/app
# The licence checks run on the four staged surfaces, which the workflow's app and app-wasm jobs build and run them
# on; a system part has none of them.
set -- "$@" --ignore=tests/system/py/test_distribution_licences.py
# The app-wasm job runs both authored and generated survey cases after wasm-toolchain.
set -- "$@" --ignore=tests/system/py/test_survey_events.py
# tools/ci/core-tests.sh runs these with the core tests; here they would run a second time.
if [ "$tier" != cif ]; then
  for path in $(grep '^command=(' tools/ci/core-tests.sh | grep -o 'tests/system/py/[a-z0-9_]*\.py'); do
    set -- "$@" "--ignore=$path"
  done
fi
if [ -n "${EDI_TEST_LIST:-}" ]; then  # the build job's list
  export EDI_OUTCOME_PART="$tier"
  exec python -m pytest -p tools.ci.outcomes -q "$@" --collect-only
fi
export EDI_OUTCOME_PART="$tier $part/$parts" EDI_SYSTEM_PART="$part/$parts" EDI_SYSTEM_SECONDS="$own"
# The native download tests use a recorded libcurl, which they never build themselves
# (tests/fixtures/native_transport/README.md). It is a Linux fixture of two small C files.
if [ "$(uname -s)" = Linux ] && [ -z "${EDI_TRANSPORT_FIXTURE_DIR:-}" ]; then
  CMAKE_GENERATOR=Ninja python tests/fixtures/native_transport/build.py build/recorded-transport \
      --curl-headers "$CONDA_PREFIX/include" > build/recorded-transport.log 2>&1 ||
    { cat build/recorded-transport.log >&2; echo "system-tests-part: the recorded transport did not build" >&2; exit 2; }
fi
# The transaction tests link to the observer the app job built (tutorial-transactions-ready put it in place).
# Without its receipt they build an app of their own in their setup, which takes longer than a setup may.
if [ -z "${EDI_TRANSACTION_RECEIPT:-}" ] && [ -f build/tutorial-transactions/receipt.json ]; then
  export EDI_TRANSACTION_RECEIPT="$PWD/build/tutorial-transactions/receipt.json"
fi
# The scan tests' observer comes from a job of its own. CI names its receipt even when it is missing, so that those tests
# fail at once instead of building an app in their setup. A local run builds it as before.
if [ -n "${GITHUB_ACTIONS:-}" ] && [ "$(uname -s)" = Linux ] && [ "$tier" = system ]; then
  python tools/ci/scan_probe.py ready
  export EDI_SCAN_APP_PROBE_RECEIPT="$PWD/build/scan-probe/receipt.json"
fi
if [ -n "${GITHUB_ACTIONS:-}" ]; then
  # Observers compile copies of the same app under pytest's folders: with relative paths the compiler cache
  # serves one copy's objects to the next. An app needs more room than the core cache's limit; nothing is saved.
  CCACHE_BASEDIR="$(python -c 'import os, tempfile; print(os.path.realpath(tempfile.gettempdir()))')"
  export CCACHE_BASEDIR CCACHE_NOHASHDIR=true CCACHE_MAXSIZE=4G
fi
exec python -m pytest -p tools.ci.outcomes -p tools.ci.system_split -q "$@" \
    --durations-path "$own" --store-durations
