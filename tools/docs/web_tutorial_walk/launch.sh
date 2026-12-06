#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

tools=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$tools/../../.." && pwd)
site=$(realpath "${1:?packed edi site directory}")
walk=$(realpath -m "${2:?new evidence directory}")
chrome=$(realpath "${3:?headed Chromium executable}")
test -x "$chrome"
test -s "$site/index.html"
test -s "$site/build.json"
test -s "$site/BUILD-INFO.txt"
mkdir -m 700 -- "$walk"
mkdir -m 700 -- "$walk/profile" "$walk/xdg-runtime" "$walk/config"
cp -- "$site/BUILD-INFO.txt" "$site/build.json" "$walk/"

export XDG_RUNTIME_DIR="$walk/xdg-runtime" XDG_CONFIG_HOME="$walk/config"
export EDI_CAPTURE_WIDTH=1440 EDI_CAPTURE_HEIGHT=900 LP_NUM_THREADS=2
unset QT_QPA_PLATFORM
source "$repo/tools/ci/app-platform.sh"
app_capture_platform 'Browser tutorial walk'
printf '%s\n' "$DISPLAY" >"$walk/display"

# Xwayland has no window manager of its own to focus the file picker.
xfwm4 --compositor=off >"$walk/window-manager.log" 2>&1 &
window_manager=$!
APP_DISPLAY_PIDS="$window_manager $APP_DISPLAY_PIDS"

python "$tools/serve.py" "$site" "$walk/port" >"$walk/http.log" 2>&1 &
server=$!
APP_DISPLAY_PIDS="$server $APP_DISPLAY_PIDS"
_app_await 'Browser tutorial walk' "$server" "[ -s \"\$walk/port\" ]" 'loopback server' "$walk/http.log"

# SwiftShader provides WebGL when the capture display has no GLX.
"$chrome" --ozone-platform=x11 --use-angle=swiftshader --enable-unsafe-swiftshader \
    --user-data-dir="$walk/profile" --no-first-run --no-default-browser-check --disable-sync \
    --disable-background-networking --no-proxy-server \
    --disable-crash-reporter --enable-logging=stderr --window-position=0,0 --window-size=1440,900 \
    --app="http://127.0.0.1:$(cat "$walk/port")/" >"$walk/chromium.log" 2>&1
