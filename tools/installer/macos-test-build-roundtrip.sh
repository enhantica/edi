#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

version=${1:?expected test build version}
repository=${2:?qualified macOS repository path}
evidence=${3:?evidence directory}
test -s "$repository/Updates.xml"
repository_url=$(python3 -c 'from pathlib import Path; import sys; print(Path(sys.argv[1]).resolve().as_uri() + "/")' "$repository")
work=$(mktemp -d "${RUNNER_TEMP:?}/macos-test-build.XXXXXXXX")
mount="$work/mount"
target="$work/installed"
mkdir -p "$mount" "$evidence"

baseline=26.18
asset="EasyDiffraction-Offline-$baseline-macOS-arm64.dmg"
gh release download "v$baseline" --repo enhantica/edi --dir "$work" --pattern "$asset" --pattern SHA256SUMS
(
    cd "$work"
    awk -v asset="$asset" '$2 == asset { print; count++ } END { exit count != 1 }' SHA256SUMS > installer.sha256
    shasum -a 256 -c installer.sha256
)

# Mark the download and installer, and later mark the updated app before its first open.
quarantine="0081;$(printf '%x' "$(date +%s)");GitHub Actions;"
xattr -w com.apple.quarantine "$quarantine" "$work/$asset"
hdiutil attach -nobrowse -readonly -mountpoint "$mount" "$work/$asset"
trap 'hdiutil detach "$mount"' EXIT
installer="$work/EasyDiffraction Installer.app"
ditto "$mount/EasyDiffraction Installer.app" "$installer"
hdiutil detach "$mount"
trap - EXIT
xattr -w com.apple.quarantine "$quarantine" "$installer"

bundle_value() {
    plutil -extract "$2" raw -o - "$1/Contents/Info.plist"
}

installed_version() {
    python3 - "$target/components.xml" <<'PY'
import sys
import xml.etree.ElementTree as ET

packages = ET.parse(sys.argv[1])
versions = [
    item.findtext("Version") for item in packages.findall("Package")
    if item.findtext("Name") == "org.easydiffraction.app"
]
if len(versions) != 1 or not versions[0]:
    raise SystemExit("Expected one installed EasyDiffraction application component")
print(versions[0])
PY
}

app="$target/EasyDiffraction.app"
ifw_options=(--verbose --accept-licenses --default-answer --confirm-command)
bootstrap="$installer/Contents/MacOS/$(bundle_value "$installer" CFBundleExecutable)"
"$bootstrap" --root "$target" "${ifw_options[@]}" install
installed=$(installed_version)
echo "Installed stable version $installed"
test "$installed" = "$baseline"
executable="$app/Contents/MacOS/$(bundle_value "$app" CFBundleExecutable)"
stable_checksum=$(shasum -a 256 "$executable")

tool="$target/MaintenanceTool.app"
maintenance="$tool/Contents/MacOS/$(bundle_value "$tool" CFBundleExecutable)"
"$maintenance" --set-temp-repository "$repository_url" "${ifw_options[@]}" update
updated=$(installed_version)
echo "Updated app version $updated, expected $version"
test "$updated" = "$version"
test "$(shasum -a 256 "$executable")" != "$stable_checksum"

xattr -w com.apple.quarantine "$quarantine" "$app"
xattr -p com.apple.quarantine "$app"
spctl --status
signature=0
assessment=0
launch=0
codesign --verify --deep --strict --verbose=2 "$app" || signature=$?
spctl --assess --type execute --verbose=4 "$app" || assessment=$?
open -n "$app" || launch=$?
sleep 10
capture=0
screencapture -x "$evidence/first-launch.png" || capture=$?
if [[ "$capture" == 0 && ! -s "$evidence/first-launch.png" ]]; then
    capture=1
fi

running=no
if ps -axo command= | awk -v executable="$executable" '
    $0 == executable || index($0, executable " ") == 1 { found = 1 }
    END { exit !found }
'; then
    running=yes
fi
{
    printf 'Stable version: %s\nUpdated version: %s\n' "$installed" "$updated"
    printf 'codesign status: %s\nspctl status: %s\nopen status: %s\n' "$signature" "$assessment" "$launch"
    printf 'App process running: %s\nscreencapture status: %s\n' "$running" "$capture"
} | tee "$evidence/result.txt"
[[ "$signature" == 0 && "$assessment" == 0 && "$launch" == 0 && "$running" == yes ]]
