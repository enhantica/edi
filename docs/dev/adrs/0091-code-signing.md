# 0091. Code signing and notarisation on macOS and Windows

- **Status:** Accepted
- **Date:** 2026-11-16
- **Implementation:** ✅ Implemented
- **Priority:** High

**Amended 2026-11-27 (ADR-0108):** the runtime helpers signed here are Codex's. The Claude and GitHub Copilot binaries are shipped unmodified and keep their vendor signatures; packaging checks those signatures and the pinned SHA-256 instead.

**Amended 2026-11-27 ([ADR-0109](0109-replacing-the-maintenance-tools-own-files.md)):** Linux has the maintenance
tool's component too, carrying only the tool's runtime and no separately signed binary.

## Context

The installers from [ADR-0071](0071-desktop-installers.md) are unsigned. macOS refuses to open them until the
user allows them in System Settings, and Windows SmartScreen warns about an unknown publisher. Both put off
new users. EasyDiffractionBeta signed its macOS installer with the European Spallation Source Developer ID
and had a Windows step prepared but disabled. easyscience keeps its signing credentials as organisation
secrets with `CODESIGN_<OS>_` names, listed in its organisation discussion on GitHub secrets.

## Decision

**Identity.** The app is signed as the European Spallation Source:

| | Value |
|---|---|
| Apple team | `W2AG9MPZ43` |
| Apple signing identity | `Developer ID Application: European Spallation Source Eric (W2AG9MPZ43)` |
| Windows | the DigiCert KeyLocker key pair, reached by its alias |

**Bundle and component ids.** The project now owns easydiffraction.org, so the ids use that domain:

| Where | Before | After |
|---|---|---|
| macOS bundle id (`app/CMakeLists.txt`) | `org.easyscience.easydiffraction` | `org.easydiffraction.app` |
| Installer component, app (`tools/installer/package.py`) | `org.easyscience.edi` | `org.easydiffraction.app` |
| Installer component, AI assistant | `org.easyscience.edi.assistant` | `org.easydiffraction.app.assistant` |
| Installer component, maintenance tool (macOS, Windows; on Linux its runtime only) | `org.easyscience.edi.maintenancetool` | `org.easydiffraction.app.maintenancetool` |
| Settings organisation (`app/main.cpp`) | `EasyScience` | `EasyDiffraction` |

Existing users keep their preferences and update in place. On its first start the app copies the old settings
file (`EasyScience/EasyDiffraction.ini`) to the new one when the new one is missing or empty, and moves the old data
and configuration folders (assistant history, logs) to the new names when the new folders do not exist yet, so it
happens once and the old file stays as it was. Each new component's `Replaces` names its old id, so the installed
maintenance tool removes the old component and installs the new one in the same update.

**Secrets and variables** (GitHub Actions, repository level on edi). The names follow easyscience's:

| Name | Kind | Content |
|---|---|---|
| `CODESIGN_MAC_CERT_P12_BASE64` | secret | base64 of the `.p12` holding the Developer ID Application certificate and its private key |
| `CODESIGN_MAC_CERT_P12_PASSWORD` | secret | the `.p12` password |
| `CODESIGN_MAC_NOTARY_APPLE_ID` | secret | the Apple ID used for notarisation, a member of the team above |
| `CODESIGN_MAC_NOTARY_PASSWORD` | secret | an app-specific password for that Apple ID |
| `CODESIGN_MAC_TEAM_ID` | variable | `W2AG9MPZ43` |
| `CODESIGN_MAC_IDENTITY` | variable | the signing identity above |
| `CODESIGN_WIN_CERT_P12_BASE64` | secret | base64 of the KeyLocker client authentication `.p12` (not the signing key, which stays in KeyLocker) |
| `CODESIGN_WIN_CERT_P12_PASSWORD` | secret | its password |
| `CODESIGN_WIN_KEYLOCKER_HOST` | variable | `https://clientauth.one.digicert.com` |
| `CODESIGN_WIN_KEYLOCKER_API_KEY` | secret | the KeyLocker API key |
| `CODESIGN_WIN_KEYLOCKER_KEYPAIR_ALIAS` | variable | the key pair alias, `key_…` |

The team id, identity, KeyLocker host and key pair alias are variables, not secrets: the first two are shown
by every signed app, and the last two are useless without the client certificate and API key.

**Preparing the secrets.** Done once per certificate, and again when one expires.

macOS, on a Mac with the Developer ID Application certificate in Keychain Access:

1. In Keychain Access, open **My Certificates**, right-click "Developer ID Application: European Spallation
   Source Eric (W2AG9MPZ43)" and choose **Export**. Save it as `cert.p12` with a password. Exporting from My
   Certificates includes the private key.
2. Check the file: `openssl pkcs12 -in cert.p12 -nokeys -legacy | grep subject` shows the identity, and
   `openssl pkcs12 -in cert.p12 -nocerts -nodes -legacy | head -1` prints a private key line.
3. Encode it: `base64 -i cert.p12 -o cert.b64` (or `base64 -i cert.p12 | pbcopy` to copy it). The output has
   no header lines and no line breaks.
4. Paste `cert.b64` into `CODESIGN_MAC_CERT_P12_BASE64` and the export password into
   `CODESIGN_MAC_CERT_P12_PASSWORD`.
5. At account.apple.com, under **Sign-In and Security → App-Specific Passwords**, create a password for the
   notarising Apple ID and store it in `CODESIGN_MAC_NOTARY_PASSWORD`, with the Apple ID email in
   `CODESIGN_MAC_NOTARY_APPLE_ID`.
6. Delete `cert.p12` and `cert.b64` from the disk.

Windows, with the DigiCert ONE account:

1. In DigiCert ONE, download the client authentication certificate as `cert.p12` and note its password.
2. Encode it in a Command Prompt: `certutil -encode cert.p12 cert.b64`. Remove the
   `-----BEGIN CERTIFICATE-----` and `-----END CERTIFICATE-----` lines before pasting. In PowerShell,
   `[Convert]::ToBase64String([IO.File]::ReadAllBytes("cert.p12")) | Set-Content cert.b64` writes it without
   them; on macOS or Linux, `base64 -i cert.p12 -o cert.b64` does the same.
3. Store the result in `CODESIGN_WIN_CERT_P12_BASE64` and the password in `CODESIGN_WIN_CERT_P12_PASSWORD`.
4. From DigiCert ONE, store the API key in the secret `CODESIGN_WIN_KEYLOCKER_API_KEY` and the key pair alias
   in the variable `CODESIGN_WIN_KEYLOCKER_KEYPAIR_ALIAS`; the variable `CODESIGN_WIN_KEYLOCKER_HOST` is
   `https://clientauth.one.digicert.com`.
5. Delete `cert.p12` and `cert.b64` from the disk.

To check new credentials before a release, do it by hand. A public workflow must not hold the signing secrets
outside the guarded installer job, so there is no separate check workflow.

- macOS, with the `.p12` imported into a keychain: `security find-identity -v -p codesigning` lists the
  identity; `codesign --force --options runtime --timestamp --sign "<identity>" <copy of a small binary>` then
  `codesign --verify --strict` signs and checks a test file; `xcrun notarytool history --apple-id <id>
  --password <app-specific password> --team-id W2AG9MPZ43` proves the notary login.
- Windows, with DigiCert's `smctl` and the four `SM_` variables set: `smctl sign --simple --keypair-alias
  <alias> --input <copy of a small .exe>` then `signtool verify /pa` signs and checks a test file.

**What is signed.** Gatekeeper and SmartScreen check downloads. Windows App Control can also check
executables and libraries loaded from the installed application. The downloads are signed: the
installers on both systems, the command-line `edi.exe` on Windows (its ZIP passes
the mark to the extracted files) and the command-line `edi` on macOS. The EasyDiffraction app is signed too, on
both systems, so it shows its publisher and passes institutional policies and antivirus checks more easily.
The assistant's helper programs (the guard, and the runtime's code-mode host, ripgrep and sandbox helpers) and
the maintenance tool are signed as well, so every program the user runs from the installation names its
publisher. The runtime's upstream bytes are checked against their pinned checksums before the signature changes
them, and the installed payload is checked against the signed bytes.

**macOS steps**, in the installer job of `.github/workflows/installers.yml`:

1. `apple-actions/import-codesign-certs` imports the `.p12` into a temporary keychain.
2. `tools/installer/build.py` signs every executable and library inside the app bundle, then the bundle, with
   the identity and `--timestamp`, without the hardened runtime, and the same way every Mach-O file of the
   assistant runtime, which lives beside the bundle so the maintenance tool can add or remove it. The app is not notarised: the installer
   writes it to disk, so it is never quarantined, as with EasyDiffractionBeta.
3. `tools/installer/standalone_cli.py` signs the command-line `edi` and the libraries in its `.runtime` folder
   with `codesign --options runtime --timestamp` before archiving them, then sends the ZIP to
   `xcrun notarytool submit --wait` and requires the status `Accepted`. A bare executable cannot be stapled, so
   Gatekeeper looks the ticket up online.
4. **The maintenance tool.** Qt Installer Framework normally writes `MaintenanceTool.app` on the user's Mac
   from the running installer's binary. Once the installer carries a real signature, that copy no longer
   matches it and macOS kills the tool, so users could not update or uninstall (the first signed release run
   showed it). So `package.py maintenance-tool` builds the tool on its own with `binarycreator --mt`, the
   Framework's way of making a maintenance tool for separate signing, and signs, notarises and staples it like
   the installer. Both installers carry it in a virtual, always-installed component
   (`org.easydiffraction.app.maintenancetool`, carrying the app version like the other components, so the
   release, preview and Pages repository checks hold; the pages show it as the Maintenance Tool row, ticked and
   fixed, ADR-0071), whose script calls `installer.setInstallerBaseBinary`
   on the bundle; for a bundle the Framework moves it to the installation root unchanged instead of writing
   its own. An update unpacks the new tool as well; on macOS an operation of the component swaps the bundle in,
   and on Windows the Framework replaces the tool once it quits; an update that does not include the component
   keeps the installed tool (ADR-0106, [ADR-0109](0109-replacing-the-maintenance-tools-own-files.md)).
   Packaging refuses an unsigned tool when signing is on, and each test installation checks the installed
   tool with `codesign --verify --strict`, its Developer ID authority on release builds, and its checksum
   against the shipped one, before running it to uninstall. Unsigned builds sign the tool ad hoc and take the
   same path. EasyDiffractionBeta shipped a separately built tool the same way on Windows.
5. Qt Installer Framework builds the installer app. `tools/installer/package.py seal` signs it with
   `codesign --options runtime --timestamp`, notarises it the same way, staples the ticket with
   `xcrun stapler staple` and checks it with `codesign --verify` and `spctl --assess`. It then puts the app into
   the download disk image and signs, notarises and staples the image the same way (ADR-0071). This runs for the
   offline and the online installer. Since 2026-11-23 the image is built by `dmgbuild` rather than
   `hdiutil create`, so its Finder window layout and volume icon are written into it (ADR-0071, "Download names
   and the macOS disk image"); the app inside is named "EasyDiffraction Installer.app", and signing,
   notarising and stapling the app and the image are unchanged. The image file's own icon is set after the image
   is signed, since it lives in extended attributes.

**Windows steps**, in the same job:

1. Decode the client `.p12` and set `SM_CLIENT_CERT_FILE`. `digicert/code-signing-software-trust-action@v1` in
   simple-signing mode, without an input, installs `smctl`. `SM_HOST`, `SM_API_KEY` and
   `SM_CLIENT_CERT_PASSWORD` are set only on the steps that sign.
2. With `smctl sign --simple`, `tools/installer/build.py` signs the staged Windows executable images,
   including Qt and voice libraries and plugins, before the installer records their checksums. Libraries
   with a valid timestamped signature keep it, including the Microsoft runtime. ADR-0108's vendor
   runtime rules still apply. `standalone_cli.py` signs `edi.exe` before archiving the command-line
   download, `package.py maintenance-tool` signs the maintenance tool, and `package.py seal` signs each installer.
3. **The maintenance tool** takes the macOS path, except that Windows' `binarycreator` has no `--mt`: the tool is
   the Framework's own `installerbase.exe`, which the installer runs from as is, keeping its pages and data in
   `maintenancetool.dat` beside it. It is signed and shipped in the
   same hidden component, whose script calls `installer.setInstallerBaseBinary` on the shipped
   `MaintenanceTool.exe`. Each test installation checks that the installed tool is the shipped one (checksum)
   and, on release builds, its signature and timestamp.
4. `signtool verify /pa /tw` checks the signature and timestamp on each file signed by the release
   and on the installed app of each test installation.

**Linux** has no separately signed tool: Linux installers are not signed, and the Framework writes the tool from
its own binary. The tool's component exists on Linux too, but carries only `installer-runtime/`, the libraries the
tool loads, so an update swaps them like the macOS bundle and a failed update puts them back (ADR-0071,
[ADR-0109](0109-replacing-the-maintenance-tools-own-files.md)).

**When release signing runs.** A manual installer run on this repository's `main` with a release plan or
a preview-release preparation sets `EDI_CODESIGN` for the signing steps. Signed jobs use the GitHub environment
`codesign`; jobs that build without release signing use `crysta-sdk`. An unsigned build signs the app ad hoc
as before and still runs every installer check. When signing is on, a missing credential, a refused signature
or a rejected notarisation fails the job, and nothing is uploaded or published. Linux installers are not
signed. Every installer check runs on the signed installers.

**Temporary test-build exception (2026-12-02).** An installer dispatch on `dev` with both
`prepare_preview_release` and `publish_components` uses the release Developer ID and Apple notary credentials.
The macOS app itself uses the hardened runtime and gets a stapled ticket before packaging, with its audio entitlements
kept on the bundle. This lets Gatekeeper assess the app delivered by a component update. The macOS installer job uses
the existing `codesign` environment, whose branch policy must allow `dev` for this exception. Pull requests, pushes and
diagnostic dispatches keep their ordinary signing rules.

On hosted macOS, the pre-publication assessment installs the public 26.18 offline installer per user and
updates it through its Maintenance Tool using the qualified local repository. Publication requires valid
signatures and Gatekeeper's Notarized Developer ID acceptance. A recovered installer attempt needs its own
successful assessment.

After publication, a bounded poll waits for the public testing feed and macOS repository. A fresh hosted
macOS runner installs 26.18, sets `update-channel.txt` as the app's Preferences switch does, and adds the
public repository through 26.18's headless Maintenance Tool. It verifies the updated signature and
Gatekeeper assessment, then opens the quarantined bundle with the app's own window capture and startup
receipt enabled. Launch and capture have a 60-second limit. The hosted job uploads the app's window PNG,
startup receipt and logs. A missing receipt or capture fails the round trip, while the published build
remains available.

Windows test builds can use the existing DigiCert KeyLocker signer when the maintainers confirm capacity and set the
repository variable `CODESIGN_WIN_TEST_BUILDS` to `true`. DigiCert documents an allowance of 1,000 signatures per
certificate or renewal, with additional units available. Azure Artifact Signing includes 5,000 signatures per month
on Basic or 100,000 on Premium, with per-signature overage. This workflow uses KeyLocker for Windows. The maintainer
checks its remaining allowance before opting in. See [DigiCert KeyLocker signatures](https://docs.digicert.com/en/digicert-keylocker/keylocker-signatures.html)
and [Microsoft Artifact Signing tiers](https://learn.microsoft.com/azure/artifact-signing/how-to-change-sku).

**SmartScreen reputation.** A new certificate has no reputation yet, so Windows SmartScreen can still warn on a
signed installer; the install guide says what to do. The release run's last step (`tools/release/smartscreen.py`,
never failing the release) uploads the Windows online installer with the text to paste as the artifact
`smartscreen-submission` and writes the steps of Microsoft's file submission to the run's summary: submit only while a
fresh download still shows the warning, by hand, as Microsoft offers no submission API.

## Consequences

macOS opens the installer and the app without warnings, and Windows shows the European Spallation Source as
publisher. Every release depends on Apple's notary service and on DigiCert KeyLocker being available; when
either is down, the release waits. The credentials expire: the Developer ID certificate after five years,
the app-specific password when the Apple ID's password changes, the KeyLocker key when its certificate
lapses. A release that fails to sign stops rather than shipping unsigned.

## Alternatives considered

- **App Store Connect API key for notarisation** instead of an Apple ID and app-specific password. It belongs
  to the team rather than a person and keeps working when that person's account changes. It needs an admin
  of the Apple team to create it; it can replace the two `NOTARY` secrets later without other changes.
- **Keep the `org.easyscience` ids.** Rejected: the project has its own domain, and changing ids later
  would cost the same migration again.
- **Sign on pull requests too.** Rejected: fork pull requests cannot have secrets, and the signing checks are
  the same on `main`.
