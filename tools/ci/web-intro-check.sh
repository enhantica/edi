#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The start page's intro in wasm-toolchain's Chrome and WebKit (tools/ci/web_intro_check.mjs).
#
#   pixi run --skip-deps bash tools/ci/web-intro-check.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# shellcheck source=tools/ci/wasm-env.sh
. "$ROOT/tools/ci/wasm-env.sh"
wasm_check_driver_node web-intro-check
CHROME="$EDI_WASM_TOOLCHAIN/chrome-$EDI_WASM_CHROME/chrome-headless-shell/linux-$EDI_WASM_CHROME/chrome-headless-shell-linux64/chrome-headless-shell"
PW="$(wasm_playwright_dir)"
if [ ! -e "$CHROME" ] || [ ! -e "$PW/.edi-installed" ]; then
  echo "web-intro-check: no toolchain in $EDI_WASM_TOOLCHAIN — run: pixi run -e app wasm-toolchain" >&2
  exit 1
fi
node tools/ci/web_intro_check.mjs chrome "$CHROME"
PLAYWRIGHT_BROWSERS_PATH="${PLAYWRIGHT_BROWSERS_PATH:-$PW/browsers}" node tools/ci/web_intro_check.mjs webkit "$PW"
