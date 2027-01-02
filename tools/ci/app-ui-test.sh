#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The UI test (edi ADR-0015): play the demo in its three parts (`edi_app --demo <dir> --demo-part <n>`) and compare its
# pictures with the one committed set by SSIM (a tile below 0.90 or an image below 0.98 fails; a missing or differently
# sized image fails). The parts are this script's arguments, else $EDI_DEMO_PARTS, else all. The pictures and the
# similarity maps of failures are left in build/app/ui-actual and build/app/ui-diff, and the pictures of steps without
# an expected one, which nothing compares, in build/app/ui-other (CI uploads all three).
set -euo pipefail
cd "$(dirname "$0")/../.."
committed=docs/dev/design/app-screenshots/edi
actual=build/app/ui-actual
other=build/app/ui-other
expected=build/app/ui-expected
diff_dir=build/app/ui-diff

# One part: played, then compared with the expected pictures of its own steps.
if [ "${1:-}" = --play ]; then
    part="$2"
    # In a job with a time limit, a walk that cannot end before it fails by name instead of being cut off.
    if [ -n "${EDI_JOB_DEADLINE:-}" ]; then
        left=$((EDI_JOB_DEADLINE - $(date +%s)))
        if [ "$left" -lt 240 ]; then
            echo "app-ui-test: part $part not run, ${left} s before the job time limit" >&2
            exit 1
        fi
    fi
    source tools/ci/app-platform.sh
    app_capture_platform app-ui-test
    # What the images were drawn on, for app-ui-bless's provenance.
    echo "QT_QPA_PLATFORM=$QT_QPA_PLATFORM${APP_DISPLAY:+ ($APP_DISPLAY)}" > build/app/ui-actual.platform
    status=0
    build/app/app/edi_app --demo "$actual/$part" --demo-part "$part" || status=$?
    mkdir -p "$other/$part" "$expected/$part"
    for picture in "$actual/$part"/*.png; do
        if [ -f "$picture" ] && [ ! -f "$committed/$(basename "$picture")" ]; then mv "$picture" "$other/$part/"; fi
    done
    echo "app-ui-test: part $part, $(find "$other/$part" -name '*.png' | wc -l) pictures without an expected one in $other"
    [ "$status" -eq 0 ] || exit "$status"
    # An expected picture belongs to the part that plays its step; one whose step is gone to the first part.
    for picture in "$committed"/*.png; do
        name="$(basename "$picture" .png)"
        of="$(awk -F '\t' -v name="$name" '$3 == name { print $1 }' "$actual/$part/steps.tsv")"
        if [ "${of:-1}" = "$part" ]; then cp "$picture" "$expected/$part/"; fi
    done
    if ! compgen -G "$expected/$part/*.png" > /dev/null; then
        echo "app-ui-test: part $part played to its end; no step of it has an expected picture"
        exit 0
    fi
    build/app/app/edi_app_ui_compare \
        --actual "$actual/$part" --expected "$expected/$part" --diff "$diff_dir/$part"
    exit
fi

for binary in build/app/app/edi_app build/app/app/edi_app_ui_compare; do
    if [ ! -x "$binary" ]; then
        echo "app-ui-test: $binary is not built - run 'pixi run -e app app-build' first" >&2
        exit 1
    fi
done
rm -rf "$actual" "$other" "$expected" "$diff_dir" build/app/ui-actual.platform
mkdir -p "$actual"
parts="${*:-${EDI_DEMO_PARTS:-1 2 3}}"
red=0
for part in $parts; do
    python tools/ci/outcomes.py demo "$part" -- bash tools/ci/app-ui-test.sh --play "$part" || red=1
done
exit "$red"
