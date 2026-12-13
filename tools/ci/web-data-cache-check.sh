#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The browser's kept data cache in headless Chrome (tools/ci/web_data_cache_check.mjs): its page code built with the
# pinned Emscripten, the app's file system flags, and wasm-toolchain's Chrome.
#
#   pixi run --skip-deps bash tools/ci/web-data-cache-check.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# shellcheck source=tools/ci/wasm-env.sh
. "$ROOT/tools/ci/wasm-env.sh"
wasm_check_driver_node web-data-cache-check
NODE="$(command -v node)"  # the environment's, before emsdk puts its own older one first
CHROME="$EDI_WASM_TOOLCHAIN/chrome-$EDI_WASM_CHROME/chrome-headless-shell/linux-$EDI_WASM_CHROME/chrome-headless-shell-linux64/chrome-headless-shell"
EMSDK="$EDI_WASM_TOOLCHAIN/emsdk-$EDI_WASM_EMSDK"
if [ ! -e "$CHROME" ] || [ "$(cat "$EMSDK/.edi-installed" 2>/dev/null)" != "$EDI_WASM_EMSDK" ]; then
  echo "web-data-cache-check: no toolchain in $EDI_WASM_TOOLCHAIN — run: pixi run -e app wasm-toolchain" >&2
  exit 1
fi
# shellcheck disable=SC1091
EMSDK_QUIET=1 . "$EMSDK/emsdk_env.sh" >/dev/null
exec "$NODE" tools/ci/web_data_cache_check.mjs "$CHROME"
