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
codesign --verify --deep --strict --verbose=2 "$app"
assessment_status=0
assessment=$(LC_ALL=C spctl --assess --type execute --verbose=4 "$app" 2>&1) || assessment_status=$?
printf '%s\n' "$assessment"
if [[ "$assessment_status" != 0 ]] || ! grep -Fxq 'source=Notarized Developer ID' <<< "$assessment"; then
    echo 'Gatekeeper did not accept the updated app as a notarized Developer ID build.'
    exit 1
fi
{
    printf 'Stable version: %s\nUpdated version: %s\n' "$installed" "$updated"
    printf 'codesign status: 0\nspctl status: 0\n'
    printf '%s\n' "$assessment"
} | tee "$evidence/result.txt"
printf 'app=%s\nexecutable=%s\n' "$app" "$executable" >> "${GITHUB_OUTPUT:?}"
