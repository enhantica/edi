#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# CI runs the verified producer targets. Local app test tasks still build the target they need.
set -euo pipefail
target="$1"
binary="$2"
if [ "${EDI_CI_APP_TRANSFER:-}" = 1 ]; then
    [ -x "build/app/$binary" ] || { echo "App artifact omitted $binary" >&2; exit 1; }
else
    python tools/ci/compile_large.py build/app "$target"  # the largest first, for the memory
    cmake --build build/app --target "$target" -j 4
fi
