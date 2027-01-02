#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Build the edi app for the browser (edi ADR-0023) with the multithreaded Qt wasm kit, then the site zip
# (tools/ci/wasm-pack.sh). Run in the app environment, after wasm-toolchain:
#   pixi run -e app wasm-build                 # the multithread build and zip
#   pixi run -e app wasm-build multithread     # the build without packing
#
# crysta comes compiled for wasm, as the pinned commit's `wasm32` archive, from its public release
# (ADR-0148) or, at a desk, `pixi run -e app crysta-compile wasm32`. Nothing here compiles it.
#
# Trees: build/wasm/<kit>/{crysta-prefix,app}. The app configures incrementally per kit.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# Refuse removed or unknown targets before configuring or compiling anything.
if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != multithread ]; }; then
  echo "wasm-build: only the multithread build is supported" >&2
  exit 2
fi
# shellcheck source=tools/ci/wasm-env.sh
. "$ROOT/tools/ci/wasm-env.sh"
: "${CONDA_PREFIX:?run this in the app pixi environment: pixi run -e app wasm-build}"

EMSDK="$EDI_WASM_TOOLCHAIN/emsdk-$EDI_WASM_EMSDK"
EIGEN_DIR="$EDI_WASM_TOOLCHAIN/eigen-$EDI_WASM_EIGEN/share/eigen3/cmake"
QT="$EDI_WASM_TOOLCHAIN/qt/$EDI_WASM_QT"
if [ "$(cat "$EMSDK/.edi-installed" 2>/dev/null)" != "$EDI_WASM_EMSDK" ] || [ ! -d "$EIGEN_DIR" ]; then
  echo "wasm-build: no toolchain in $EDI_WASM_TOOLCHAIN — run: pixi run -e app wasm-toolchain" >&2
  exit 1
fi
# shellcheck disable=SC1091
EMSDK_QUIET=1 . "$EMSDK/emsdk_env.sh" >/dev/null
emcc_version="$(emcc -dumpversion)"
if [ "$emcc_version" != "$EDI_WASM_EMSDK" ]; then
  echo "wasm-build: emcc is $emcc_version, edi pins $EDI_WASM_EMSDK" >&2
  exit 1
fi
# The app environment's compilers, their flags (-march, -fno-plt, …: the host's) and its compiler cache are
# the native build's; Emscripten's toolchain names its own.
unset CC CXX CFLAGS CXXFLAGS CPPFLAGS LDFLAGS DEBUG_CFLAGS DEBUG_CXXFLAGS DEBUG_CPPFLAGS
unset CMAKE_CXX_COMPILER_LAUNCHER CMAKE_C_COMPILER_LAUNCHER
# With a compiler cache configured (CI's .github/actions/ccache), Emscripten runs its clang through it.
if [ -n "${CCACHE_DIR:-}" ] && command -v ccache >/dev/null 2>&1; then
  export EM_COMPILER_WRAPPER=ccache
fi
# The app environment hosts Qt's build tools only. Without CONDA_PREFIX, crysta's package config takes Eigen from
# Eigen3_DIR (the wasm one) instead of looking for it in that environment.
HOST="$CONDA_PREFIX"
unset CONDA_PREFIX

SHA="$(python "$ROOT/tools/ci/crysta_sdk.py" pins "$ROOT/pixi.toml")"
KEY="$(bash "$ROOT/tools/ci/crysta-compile.sh" --key wasm32)"

build_kit() {
  local flavour=multithread kit out crysta
  kit="$QT/wasm_$flavour"
  wasm_check_emsdk_pin "$kit"
  out="$ROOT/build/wasm/$flavour"
  # CMake and automoc need one physical graph path even through a build/wasm alias.
  mkdir -p "$out"
  out="$(cd "$out" && pwd -P)"

  [ -n "${CI:-}" ] || python "$ROOT/tools/ci/crysta_archives.py" desk wasm32 >&2
  crysta="$(python "$ROOT/tools/ci/crysta_sdk.py" fetch --platform wasm32 --key "$KEY")"
  echo "${crysta%%$'\n'*}"  # the archive's provenance line, then its folder
  if [ "$(cat "$out/crysta-prefix/.edi-wasm-key" 2>/dev/null)" != "crysta $SHA $KEY" ]; then
    rm -rf "$out/crysta-prefix"
    cp -R "${crysta##*$'\n'}" "$out/crysta-prefix"
    printf 'crysta %s %s\n' "$SHA" "$KEY" >"$out/crysta-prefix/.edi-wasm-key"
  fi

  echo "wasm-build: the app for $flavour"
  local args=(-S . -B "$out/app" -G Ninja --no-warn-unused-cli -DCMAKE_BUILD_TYPE=Release
    -DEDI_BUILD_APP=ON -DEDI_BUILD_BINDINGS=OFF -DEDI_APP_ASSISTANT=OFF -DEDI_WORKER_OWNER_THREAD=OFF
    -DEDI_WERROR="${EDI_WERROR:-OFF}"
    -DEDI_RELEASE_VERSION= -DEDI_RELEASE_HISTORY="$ROOT/data/releases.json"
    -DQT_HOST_PATH="$HOST" -DQT_HOST_PATH_CMAKE_DIR="$HOST/lib/cmake"
    -Dcrysta_DIR="$out/crysta-prefix/lib/cmake/crysta" -DEigen3_DIR="$EIGEN_DIR")
  # The multithread build starts its Web Workers with the page: Qt's four, the calculation worker and crysta's fill pool
  # (one thread fewer than the thread policy's max(1, cores - 2) team), so a fit never waits for a browser to start
  # one. Qt passes the value to Emscripten, which evaluates it in the page.
  args+=(-DQT_WASM_PTHREAD_POOL_SIZE=navigator.hardwareConcurrency+4)
  if [ -n "${EDI_GUI_COMPONENTS_SRC:-}" ]; then
    args+=(-DFETCHCONTENT_SOURCE_DIR_GUI_COMPONENTS="$EDI_GUI_COMPONENTS_SRC")
  fi
  # qt-cmake carries no exec bit in Qt's all_os archive.
  sh "$kit/bin/qt-cmake" "${args[@]}"
  # Fewer parallel compiles and link threads: the hosted runner runs out of memory with HDF5 in the build.
  BINARYEN_CORES=2 cmake --build "$out/app" --target edi_app -j 2
  # The app read every file the pull request's compile jobs left to the browser (ADR-0153).
  python "$ROOT/tools/ci/portable_compile.py" --project edi --built "$out/app" --target edi_app \
    --on web/wasm
  # The web app carries no AI assistant (ADR-0023 §6): the linked kit is checked for its names.
  bash "$ROOT/tools/ci/wasm-assistant-check.sh" "$out/app"
  printf '%s\n' "$SHA" >"$out/app/app/CRYSTA_SOURCE_SHA"
  ls -l "$out/app/app/edi_app.wasm"
}

build_kit
if [ "$#" -eq 0 ]; then
  bash "$ROOT/tools/ci/wasm-pack.sh"
fi
