#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Check the packed web app (edi ADR-0023) from its zip, as it is delivered: the given pytest files (the wasm crysta
# CLI's fit against the native reference, the zip's contents), then the given browser driver in each case (the
# multithreaded build with headers, the multithreaded build through the
# service-worker shim). Screenshots and logs go to OUT.
#
#   pixi run wasm-check <out dir> <browser driver> <pytest file>...
#   pixi run wasm-check <out dir> <browser driver> --project-open-click-only
#
# Needs wasm-build's output (build/wasm), wasm-toolchain's Chrome and the environment's Node.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# shellcheck source=tools/ci/wasm-env.sh
. "$ROOT/tools/ci/wasm-env.sh"

if [ "$#" -lt 3 ]; then
  echo "usage: wasm-check.sh <out dir> <browser driver> <pytest file>..." >&2
  exit 2
fi
OUT="$(mkdir -p "$1" && cd "$1" && pwd)"
DRIVER="$2"
shift 2

CHROME="$EDI_WASM_TOOLCHAIN/chrome-$EDI_WASM_CHROME/chrome-headless-shell/linux-$EDI_WASM_CHROME/chrome-headless-shell-linux64/chrome-headless-shell"
ZIP="$ROOT/build/wasm/edi-webapp.zip"
for need in "$CHROME" "$ZIP"; do
  if [ ! -e "$need" ]; then
    echo "wasm-check: $need is missing — run pixi run -e app wasm-toolchain and wasm-build first" >&2
    exit 1
  fi
done
wasm_check_driver_node wasm-check

SITE="$OUT-site"  # beside OUT, so an upload of OUT carries the evidence without a second copy of the app
rm -rf "$SITE"
python -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$ZIP" "$SITE"

status=0
if [ "$#" -ne 1 ] || [ "$1" != --project-open-click-only ]; then
  export EDI_WASM_ZIP="$ZIP"
  export EDI_WASM_CLI_MULTITHREAD="$ROOT/build/wasm/multithread/crysta-prefix/bin/crysta.js"

  # A reference that cannot be written fails the run, but the checks that do not read it still run; those that
  # do find the folder empty and refuse.
  REFERENCE="$(mktemp -d "$OUT/native-written.XXXXXX")"
  reference=made
  if ! bash "$ROOT/tools/ci/wasm-written-reference.sh" "$REFERENCE"; then
    echo "wasm-check: the native-written reference could not be made; checks that need it will refuse" >&2
    find "$REFERENCE" -mindepth 1 -delete
    status=1
    reference=missing
  fi
  export EDI_WASM_WRITTEN_REFERENCE="$REFERENCE"

  python -m pytest -q "$@" || status=1
  for mode in multithread shim; do
    echo "wasm-check: browser, $mode"
    began=$SECONDS
    result=0
    node --experimental-websocket "$DRIVER" "$SITE" "$mode" "$OUT/$mode" "$CHROME" --written-reference="$REFERENCE" \
      || result=$?
    # A site check that failed without its reference is recorded as status 3, never as its own failure, so a
    # known red of the check (tools/ci/known-reds.toml) cannot stand for it.
    if [ "$result" -ne 0 ] && [ "$reference" = missing ]; then result=3; fi
    # With outcomes recorded, a check listed as a known red here does not fail the step.
    if [ -n "${EDI_OUTCOMES:-}" ]; then
      python3 tools/ci/outcomes.py result "site-$mode" "$result" "$((SECONDS - began))" || status=1
    elif [ "$result" -ne 0 ]; then
      status=1
    fi
  done
else
  for mode in multithread shim; do
    echo "wasm-check: first project click, $mode"
    node --experimental-websocket "$DRIVER" "$SITE" "$mode" "$OUT/$mode" "$CHROME" "$1" || status=1
  done
fi
exit "$status"
