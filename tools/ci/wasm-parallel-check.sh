#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Check the multithread web app's browser fits (edi ADR-0023).
# Without a phase option, run the full standalone check. CI gives each phase its own step budget.
#
#   pixi run wasm-parallel-check [--controlled-benchmark] <out dir>
# On fixed hardware, --controlled-benchmark enforces the timing target even in hosted CI.
#
# The matrix (tests/system/manual/web_parallel.mjs) fits the corpus projects on both isolation routes of the packed site
# and compares one worker with the parallel thread policy on the same multithread kit. crysta's own suite witnesses its
# threads and its vector kernels. Needs wasm-build's output, wasm-toolchain's Chrome, and the environment's Node.
# Exit status 41 is the matrix's own failure and nothing else; a missing or broken prerequisite exits 3, and any other
# error its own status, so a known red of the matrix (tools/ci/known-reds.toml) never stands for one.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# shellcheck source=tools/ci/wasm-env.sh
. "$ROOT/tools/ci/wasm-env.sh"

hosted_advisory=false
if [ "${GITHUB_ACTIONS:-}" = true ] && [ "${RUNNER_ENVIRONMENT:-}" = github-hosted ]; then
  hosted_advisory=true
fi
if [ "${1:-}" = --controlled-benchmark ]; then
  hosted_advisory=false
  shift
fi
phase=all
case "${1:-}" in
  --ci-functional-only|--ci-one-worker-only|--ci-timing-only)
    phase="${1#--}"
    shift
    ;;
esac
if [ "$#" -ne 1 ]; then
  echo "usage: wasm-parallel-check.sh [--controlled-benchmark] [--ci-functional-only|--ci-one-worker-only|--ci-timing-only] <out dir>" >&2
  exit 2
fi
OUT="$(mkdir -p "$1" && cd "$1" && pwd)"

CHROME="$EDI_WASM_TOOLCHAIN/chrome-$EDI_WASM_CHROME/chrome-headless-shell/linux-$EDI_WASM_CHROME/chrome-headless-shell-linux64/chrome-headless-shell"
ZIP="$ROOT/build/wasm/edi-webapp.zip"
if [ ! -e "$CHROME" ]; then
  echo "wasm-parallel-check: $CHROME is missing — run pixi run -e app wasm-toolchain first" >&2
  exit 3
fi
wasm_check_driver_node wasm-parallel-check || exit 3

# The unpacked site goes to a scratch folder, so an upload of OUT carries the evidence alone.
SCRATCH="$(mktemp -d)"
trap 'rm -rf "$SCRATCH"' EXIT
status=0
if [[ "$phase" = all || "$phase" = ci-*-only ]]; then
  if [ ! -e "$ZIP" ]; then
    echo "wasm-parallel-check: $ZIP is missing — run pixi run -e app wasm-build first" >&2
    exit 3
  fi
  SITE="$SCRATCH/site"
  python -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$ZIP" "$SITE"
  matrix_args=()
  matrix_output="$OUT/matrix"
  if [ "$phase" = ci-timing-only ]; then
    matrix_output="$OUT/timing"
  else
    if [ "$phase" = ci-one-worker-only ]; then
      matrix_output="$OUT/one-worker"
    else
      PW="$(wasm_playwright_dir)"
      export PLAYWRIGHT_BROWSERS_PATH="$PW/browsers" WEB_PARALLEL_PLAYWRIGHT="$PW/node_modules/playwright-core/index.mjs"
    fi
    REFERENCE="$(mktemp -d "$OUT/native-written.XXXXXX")"
    if ! bash "$ROOT/tools/ci/wasm-written-reference.sh" "$REFERENCE"; then
      echo "wasm-parallel-check: the native-written reference could not be made" >&2
      exit 3
    fi
    matrix_args+=(--written-reference="$REFERENCE")
  fi
  if [ "$phase" != all ]; then
    matrix_args+=("--$phase")
  fi
  matrix_log="$matrix_output.log"
  echo "wasm-parallel-check: the browser matrix ($phase)"
  if node --experimental-websocket tests/system/manual/web_parallel.mjs "$SITE" "$matrix_output" "$CHROME" \
    "${matrix_args[@]}" 2>&1 | tee "$matrix_log"; then
    :
  else
    matrix_status=("${PIPESTATUS[@]}")
    if [[ "$phase" != all && "$phase" != ci-timing-only ]] || [ "$hosted_advisory" != true ] ||
      [ "${matrix_status[0]}" -ne 1 ] || [ "${matrix_status[1]}" -ne 0 ] ||
      ! python "$ROOT/tools/ci/wasm-timing-advisory.py" "$matrix_log" "$ROOT/tests/fixtures/web_parallel/contract.json"; then
      status=41
    fi
  fi
  if [ "$phase" != all ] && ! grep -Fxq "wasm parallel: $phase" "$matrix_log"; then
    echo "wasm-parallel-check: the browser driver did not acknowledge $phase" >&2
    exit 3
  fi
fi

exit "$status"
