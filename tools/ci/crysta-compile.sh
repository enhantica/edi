#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Compile crysta for the browser or with ThreadSanitizer, and pack it as an archive edi's builds take
# (edi ADR-0148). The public crysta repository runs it. At a desk, in the app environment:
#
#   CRYSTA_SRC=<crysta checkout> pixi run -e app crysta-compile wasm32|linux-64-tsan
#   crysta-compile.sh --key wasm32|linux-64-tsan    print what the archive has to be compiled as
#
# The source is the pinned commit exported from the checkout (CRYSTA_SHA names another commit).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# shellcheck source=tools/ci/wasm-env.sh
. "$ROOT/tools/ci/wasm-env.sh"

# The toolchain and options of each archive. Its user refuses an archive made with others.
# Line numbers for the sanitizer's reports, without the full debug information of a private source.
TSAN_FLAGS="-fsanitize=thread -fno-omit-frame-pointer -g1"
key_of() {
  case "$1" in
    wasm32)
      echo "kit $EDI_WASM_QT/multithread emsdk $EDI_WASM_EMSDK eigen $EDI_WASM_EIGEN_SHA256 fetched threads ON simd ON sleef ON require-simd ON"
      ;;
    linux-64-tsan) echo "RelWithDebInfo $TSAN_FLAGS" ;;
    *)
      echo "crysta-compile: unknown platform '$1'" >&2
      return 2
      ;;
  esac
}
if [ "${1:-}" = --key ]; then
  key_of "${2:-}"
  exit
fi
PLATFORM="${1:-}"
KEY="$(key_of "$PLATFORM")"
: "${CONDA_PREFIX:?run this in the app pixi environment: pixi run -e app crysta-compile}"
: "${CRYSTA_SRC:?name a crysta checkout that holds the commit}"
SHA="${CRYSTA_SHA:-$(python "$ROOT/tools/ci/crysta_sdk.py" pins "$ROOT/pixi.toml")}"
TREE="$(git -C "$CRYSTA_SRC" rev-parse --verify "$SHA^{tree}")"
PYTHON="$(command -v python)"

mkdir -p "$ROOT/build"
WORK="$(mktemp -d "$ROOT/build/crysta-compile.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
python tools/ci/crysta_source_export.py "$CRYSTA_SRC" "$SHA" "$WORK/source"

# A configure failure shows where it failed, not the message, which may quote crysta's source.
configure() {
  local status=0
  "$@" >"$WORK/configure.log" 2>&1 || status=$?
  [ "$status" -eq 0 ] && return
  echo "crysta-compile: the configure failed (exit $status); its log has $(wc -l <"$WORK/configure.log") lines" >&2
  grep -aoE '^CMake Error at [^ ]+:[0-9]+ \([A-Za-z0-9_]+\):' "$WORK/configure.log" >&2 || true
  exit 1
}

options=(-S "$WORK/source" -B "$WORK/build" -G Ninja --no-warn-unused-cli -DCRYSTA_CXX_PACKAGE=ON
  -DCMAKE_INSTALL_PREFIX="$WORK/prefix")
if [ "$PLATFORM" = wasm32 ]; then
  EMSDK="$EDI_WASM_TOOLCHAIN/emsdk-$EDI_WASM_EMSDK"
  if [ "$(cat "$EMSDK/.edi-installed" 2>/dev/null)" != "$EDI_WASM_EMSDK" ]; then
    echo "crysta-compile: no toolchain in $EDI_WASM_TOOLCHAIN — run: pixi run -e app wasm-toolchain" >&2
    exit 1
  fi
  wasm_check_emsdk_pin "$EDI_WASM_TOOLCHAIN/qt/$EDI_WASM_QT/wasm_multithread"
  # shellcheck disable=SC1091
  EMSDK_QUIET=1 . "$EMSDK/emsdk_env.sh" >/dev/null
  # Emscripten's toolchain names its own compilers; the environment's, with their flags, are the host's. crysta
  # takes Eigen from a conda environment only, so without one it fetches its pinned release for the browser.
  unset CC CXX CFLAGS CXXFLAGS CPPFLAGS LDFLAGS DEBUG_CFLAGS DEBUG_CXXFLAGS DEBUG_CPPFLAGS CONDA_PREFIX
  unset CMAKE_CXX_COMPILER_LAUNCHER CMAKE_C_COMPILER_LAUNCHER
  if [ -n "${CCACHE_DIR:-}" ] && command -v ccache >/dev/null 2>&1; then
    export EM_COMPILER_WRAPPER=ccache
  fi
  configure emcmake cmake "${options[@]}" -DCMAKE_BUILD_TYPE=Release -DCRYSTA_WASM_THREADS=ON -DCRYSTA_WASM_SIMD=ON \
    -DCRYSTA_OPENMP=OFF -DCRYSTA_SLEEF=ON -DCRYSTA_REQUIRE_SIMD=ON -DCMAKE_DISABLE_FIND_PACKAGE_doctest=ON \
    -DCRYSTA_EIGEN_FETCH=ON
else
  configure cmake "${options[@]}" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_CXX_FLAGS_RELWITHDEBINFO="-O2 -DNDEBUG" \
    -DCMAKE_CXX_FLAGS="$TSAN_FLAGS -ffile-prefix-map=$WORK=. -fno-diagnostics-show-caret" -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread
fi
jobs=()
[ -z "${CMAKE_BUILD_PARALLEL_LEVEL:-}" ] || jobs=(-j "$CMAKE_BUILD_PARALLEL_LEVEL")
cmake --build "$WORK/build" "${jobs[@]}"
if [ "$PLATFORM" = wasm32 ]; then
  # The build read every file the pull request's compile jobs left to the browser (ADR-0153).
  "$PYTHON" "$ROOT/tools/ci/portable_compile.py" --project crysta --root "$WORK/source" --built "$WORK/build" \
    --on web/wasm
fi
cmake --install "$WORK/build" >/dev/null
rm -rf "$WORK/build"  # the packed copy needs the space
# The fetched Eigen installs itself too; the browser build has its own copy of that release (wasm-toolchain.sh).
rm -rf "$WORK/prefix"/{include/eigen3,share/eigen3,share/pkgconfig}
# A path of this machine in the package would break at its user's.
if grep -rlF "$WORK" "$WORK/prefix/lib/cmake" >&2; then
  echo "crysta-compile: the installed package names its build folder" >&2
  exit 1
fi
"$PYTHON" tools/ci/crysta_sdk.py pack --prefix "$WORK/prefix" --sha "$SHA" --tree "$TREE" --platform "$PLATFORM" \
  --key "$KEY" --archives "${CRYSTA_SDK_ARCHIVES:-$ROOT/build/crysta-sdk-archives}"
