#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
cd "$(dirname "$0")/../.."
if [ "$#" -lt 1 ]; then
    echo "Usage: $0 OUTPUT [--docs-script FILE] [--docs-replay]" >&2
    exit 2
fi
docs_app=${EDI_DOCS_APP:-$PWD/build/app/app/edi_app}
if [ ! -x "$docs_app" ]; then
    echo "Build edi_app first, or set EDI_DOCS_APP to its executable" >&2
    exit 2
fi
export EDI_CAPTURE_WIDTH=1480 EDI_CAPTURE_HEIGHT=800
output=$1
shift
if [[ -e "$output" && ( ! -d "$output" || -n "$(ls -A -- "$output")" ) ]]; then
    echo 'Choose an empty directory for the documentation capture.' >&2
    exit 2
fi
stage=$(mktemp -d /tmp/edi-docs.XXXXXX)
trap 'rm -rf -- "$stage"' EXIT
# A refusing walkthrough exits 1 after writing its failed manifest; that receipt is copied out too.
set +e
(
    set -e
    # The project location and saved-report notice are visible in the screenshots.
    export TMPDIR="$stage"
    source tools/ci/app-platform.sh
    app_capture_platform docs-capture
    "$docs_app" --docs-capture "$stage/bundle" "$@"
)
status=$?
set -e
if [ -d "$stage/bundle" ]; then
    mkdir -p -- "$output"
    cp -R -- "$stage/bundle/." "$output/"
fi
exit "$status"
