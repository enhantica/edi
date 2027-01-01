# ADR-0071: Self-contained desktop installers

## Status

Accepted for implementation.

## Context

The native app previously installed only its executable, notices and assistant runtime. It depended on
the developer's Qt installation. The older EasyDiffractionBeta packaged a PySide application with
PyInstaller and Qt Installer Framework, then installed and launched it in CI. Its freezing step and
online update repository do not apply to the C++ application.

## Decision

Use Qt Installer Framework 4.11.0, the latest published release at implementation time, to produce
offline qualification installers, followed by online-only distribution installers. Pin the official tools and their hashes. Build crysta from an explicit
source revision before linking edi. Use Qt's CMake deployment support to collect QML imports, platform
plugins, Qt libraries and runtime dependencies into one staged application. Stage the native assistant runtime, lifetime guard, licences and notices. No Python installation is required on the user's machine.

The installer jobs use one locked Pixi workspace on all platforms. Its Qt and native compiler pins
match the developer app workspace, with an offline gate preventing drift. Host SDKs provide the
platform-specific compiler infrastructure; users of the installed app need no Pixi environment.

Deployment is opt-in (`EDI_DEPLOY_APP`); ordinary developer and WebAssembly builds keep their existing
layout. macOS gets an application bundle; Linux and Windows get a relocatable application directory.
Suggest `/Applications/EasyDiffraction` on macOS and a home-directory default on Linux. On Windows a new
installation goes to `%LOCALAPPDATA%\Programs\EasyDiffraction` (`@ApplicationsDirUser@`: no administrator rights,
updates without elevation, where per-user programs usually live), or to `C:\Program Files\EasyDiffraction`
(`AdminTargetDir`) when the installer runs as administrator, for shared or managed machines. The controller script
sets both from the environment, because the Framework's directory variables have changed meaning between versions,
and only replaces the default, never a directory given with `--root`. Installations made before this
(`C:\Users\<name>\EasyDiffraction`) keep updating where they are, through their maintenance tool. The framework
handles authorization when the chosen location requires it.
After offline qualification, publish only the online installer. Initial component repositories use
GitHub Pages under `/repository/testing/<platform>/`. Installers are development artifacts,
without a signing identity or public release step. The Preferences update controls use the installed
maintenance tool; ordinary development and WebAssembly builds do not pretend to support native updates.
**Amended 2026-11-17 (the owner):** the testing component repositories are published with the public site behind
`https://easydiffraction.org` (edi-sites' `deploy-docs` branch, from a reviewed `public-site` environment), no longer
on GitHub Pages, which became the developers' test site deployed from edi's `dev` branch.

Extend the existing independent docs/web-app publisher rather than adding a separate site owner.
Docs updates preserve `/webapp/`, `/repository/` and `/third-party/`; a platform repository update preserves docs,
the web app and other platforms. Only a successfully deployed full-site artifact can become the next
base. The publication jobs share the same concurrency group. Keep previous versioned component
archives for downloads already in flight, reject different bytes under a reused archive identity, and
fail before publishing if the assembled site exceeds GitHub Pages' documented one-GB limit. Calendar previews retain the
current and previous testing archives once two calendar previews exist. Older testing
archives remain in their original CI artifacts. Stable archives do not participate in
testing retention.

The installed application has a bounded `--testmode <output-directory>` check. It uses fresh settings,
loads an embedded public example into a temporary directory, calculates a finite nonzero pattern with
crysta, starts the assistant executable for its version when installed, renders the real application
window, writes a screenshot and JSON receipt, and exits. It never logs in or sends a model request.
The packaging check runs with development library paths removed, installs into an isolated path with
spaces, launches the installed application, and uninstalls it. CI uploads zipped installers and the test
receipts for Linux x86-64, Windows x86-64 and macOS arm64 independently.
The installed macOS smoke check fails if startup logs a FreeType font-engine warning.

## Acceptance

- The Linux installer can install, launch, calculate, render and uninstall outside the Pixi environment.
- No runtime dependency resolves into a checkout or build environment; operating-system libraries and
  graphics drivers remain platform prerequisites rather than copied system components.
- Each platform job builds crysta first, deploys edi, creates its installer and exercises the installed app.
- A missing selected component file, failed installation, missing screenshot or failed calculation fails packaging.
- Packaging tests use local fixtures; acquisition of pinned build inputs is separate from those tests.

## Sources

- [Qt Installer Framework 4.11 release](https://www.qt.io/blog/qt-online-installer-and-qt-installer-framework-4.11.0-released)
- [Qt CMake deployment](https://doc.qt.io/qt-6/cmake-deployment.html)
- [Qt QML deployment](https://doc.qt.io/qt-6/qt-generate-deploy-qml-app-script.html)
- [Installer command line](https://doc.qt.io/qtinstallerframework/ifw-cli.html)
- [GitHub Pages limits](https://docs.github.com/en/pages/getting-started-with-github-pages/github-pages-limits)
- [Earlier installer workflow](https://github.com/easyscience/EasyDiffractionBeta/blob/master/.github/workflows/installer.yml)

## Distribution layout and mirror

GitHub Releases carries the small online installer archives. The generated component repository is a
separate static file tree on GitHub Pages. Production uses `repository/<platform>/`.
Preview installers use `repository/testing/<platform>/` so their component updates
stay separate.

`data/distribution.json` declares the primary Pages base and `https://download.easydiffraction.org/`
as the future mirror. Both use identical relative paths and immutable archive bytes. Settings
shows both full URLs. Qt stores the repositories in a set, so the row order can vary.
Production installers enable the mirror by default. Preview installers list it unchecked.
Qt Installer Framework can continue from the primary when the mirror has no metadata.
Native update metadata can try the mirror after the primary fails.
The mirror host itself is populated by the owner; no DNS or hosting change is implied.

**Amended 2026-11-10:** the primary base is a separate Pages site, `https://enhantica.github.io/edi-download/`,
because the docs site cannot hold the repositories within the Pages size limit. The `enhantica/edi-download`
repository rebuilds it from a published release's GitHub assets (component repositories, package index,
`releases/stable.json`, `SHA256SUMS`); release files themselves are downloaded from GitHub Releases. The
release carries the offline installers and the web app archive too.

Keep versioned third-party report libraries under `third-party/`, separate from application repositories.
Preserve the existing pinned vendor files and their integrity hashes. Offline reports continue to embed
those libraries and do not acquire a network dependency merely because a mirror exists.

The initial supported Linux target is Ubuntu 24.04 or newer. Preserve the official helper rather than
building a custom helper or packaging a replacement system C library for older systems.

## Bootstrap dependency qualification

The Linux IFW bootstrap itself links portable X11 and utility libraries, even when its CLI uses the
offscreen platform. Relocate a copy of `installerbase` before the framework appends its payload. Ship
its non-glibc library closure and licence files as `installer-runtime/` beside the bootstrap in the
Linux download ZIP and, for the installed maintenance tool, in the tool's own component
(`org.easydiffraction.app.maintenancetool`, which on Linux carries only this runtime). An update swaps
the new runtime in and keeps the installed one until it has succeeded, a rollback puts that one back,
and no undo ever removes the runtime in use; the control script removes it when the installation is
purged ([ADR-0109](0109-replacing-the-maintenance-tools-own-files.md)). Earlier releases kept it in the
app component, where a failed update's rollback deleted it and left the tool without its libraries.
Do not patch an already appended installer or rely on Pixi paths in the user's environment. The
operating system still supplies glibc.

Before compiling the application, CI exercises the real framework with tiny marker components:
unpack the distribution ZIP, install offline, update from a local file repository, uninstall, then
install and uninstall the online bootstrap. This gate qualifies installer transport only. The separate
full application gate still installs the real bundle, calculates and renders with crysta, checks runtime
dependencies, and removes the installation. No test reaches a public component server.

## Preserve upstream runtime bytes through deployment

Qt's application deployment finishes before the verified assistant files are staged. On macOS,
stage them outside the application bundle and sign the application independently. Verify the bundle
signature, then require every assistant member and hash to match the manifest produced from the
already verified build input.
Apply the same post-deployment membership and hash gate on all native platforms. A re-signed,
removed, extra or linked helper fails packaging even if it still launches.

Restored CI environments may retain package records without the extracted package-cache licence files.
During build-input acquisition, recover missing licences from the exact conda-forge archive identified
by the installed package's SHA-256. Extract only regular files below `info/licenses`, reject traversal
and linked members, and retain the recovered files beside the acquired installer tools. Packaging and
lifecycle tests then consume these local files without network access. Missing licences still fail.

## Bundle inventory

Write a native bundle inventory after deployment, with regular-file bytes, assistant-runtime bytes,
Qt modules and the largest files. Count link aliases once. Reject deployed native WebEngine, Charts,
Multimedia, Widgets and test-library families, which this application does not use: the native
mathematical text renderer is built without Qt Widgets (ADR-0057). Keep the complete verified assistant runtime unchanged;
its size is measured separately so it cannot be mistaken for unnecessary Qt deployment.

After the offline application check passes, qualify the online ZIP using its real component repository
through a local file URL. CI retains only online installer downloads as distribution artifacts. Keep
diagnostics small: logs, receipts, screenshot and dependency inventory, without another copy of the
large offline bootstrap. Publish testing components only on an explicit manual workflow run and only
after all platform checks succeed. Publication shares the docs/web app lock and preserves their content.
Testing component identities use `0.0.RUN.ATTEMPT` to avoid overwriting earlier downloads on a retry;
they are development candidates, not entries in the calendar release history.

Some split conda runtime outputs omit upstream licence texts entirely, rather than merely losing the
cache. Keep checksum-pinned upstream GCC runtime and FreeType notices for the exact installed package
versions and declared licences in `tools/installer/licenses`. An unknown version must acquire its own
notices or fail; it cannot borrow a nearby version's texts. Keep the FreeType acknowledgement alongside
its unchanged upstream notices. Windows environment keys are read without assuming their letter case.

Conda packages can place `info/licenses` in either their info archive or their payload archive. Check
both checksum-verified members while extracting only the licence subtree; do not extract executable
payload files during licence acquisition. Keep MSVC exception semantics when adding UTF-8 compilation
flags rather than replacing them with a source-encoding flag alone.

Each qualification lifecycle gets separate home, cache and real temporary directories. Qt IFW 4.11's
Windows self-removal helper uses a fixed `uninstall.vbs` name in the process temporary directory;
sharing that directory between independent fixture installations can collide while the earlier
helper is still finishing ([upstream implementation](https://github.com/qtproject/installer-framework/blob/4.11/src/libs/installer/packagemanagercore_p.cpp)). Isolation also prevents the online-install check from borrowing warmed
component caches from the earlier update test.

Dependency licence ownership uses the longest matching suffix of the deployed path and the locked
package inventory, refusing ties. A compiler's private copy of a runtime library must not claim the
flat deployed runtime merely because their filenames agree. The existing pinned licence extraction
and missing-notice failures still apply to each selected owner.

The public consumer invokes the engine's exported CMake compiler-check interface with the locked
packaging interpreter and compiler environment. The engine owns its fixture inventory; the consumer
workflow does not cite private source or fixture paths. A missing interface or failed check refuses
the full build.

The Windows source build and its early compiler probes use the same UTF-8, C++ exception and
standard conditional-operator flags (`/utf-8 /EHsc /Zc:ternary`). MSVC 14.44 rejected same-type owner prvalues even with those conformance flags. The engine now
uses direct in-place branch returns while keeping movement deleted. A small native probe checks
the actual public type plus both branch values and copy counts before the full build. The original
failing compiler output is retained; calculation formulas and placeholder data remain intact. [Microsoft conditional-operator conformance](https://learn.microsoft.com/en-us/cpp/build/reference/zc-ternary).

## Native symbol size

Use CMake's Linux install-time stripping for owned executable targets. The development build keeps
its symbols; only the distributed copies lose non-runtime symbols. The measured app executable
retains every allocated section's bytes, address, flags and size, and passes the real calculation
and window smoke after stripping. Qt deployment and the complete verified assistant runtime remain
untouched; the existing final runtime byte/membership gate and actual installed-app checks still
apply. Other platforms keep their existing deployment behavior until separately measured.

Every committed file keeps its exact bytes on checkout (`* -text`), including skills, notices,
vendored scripts and raw data fixtures. Windows automatic newline conversion must not invalidate
checksums or silently alter independent inputs. A real local Git clone with autocrlf enabled checks
an otherwise unlisted future skill, mixed-line-ending data and binary content. Keep upstream licence
bytes unchanged. Installer metadata and its offline fixtures explicitly decode UTF-8 instead
of using the host locale. Native Windows boundary checks run before tools are acquired or builds start.

The ordinary installer-check task delegates to the locked packaging workspace, so it needs no
unrecorded Python package in the app development environment. Compiler failures retain real native
stdout/stderr in pytest diagnostics instead of hiding them behind a subprocess exit code.

Each native installer job also builds the existing assistant lifetime host and executes the recorded
process-family shutdown fixtures against that exact build directory. Sudden owner death, ordinary
retirement and active-stream shutdown must end the guard, runtime child and descendant processes.
The test uses recorded transport, isolated fixture state and no login or network. The ordinary app
test keeps its default build directory; the installer check selects its own real binaries explicitly.

Windows stages the locked vc14_runtime and vcomp14 package DLLs beside the app before dependency
resolution. CMake searches System32 before extra search directories, so excluding system paths alone
could silently borrow a runner's redistributable. Use the workspace's exact C++/OpenMP runtime family,
including the version required by its Qt build, without replacing any verified assistant files.
Missing packages, missing DLLs and escaping inventory paths refuse deployment. The existing notices
collector includes the selected runtime packages.


MSVC builds use `/bigobj` for edi's targets. The actual Windows build exceeds the standard COFF
object section limit in the template-heavy adapter after the engine has compiled. Selecting the
extended object format applies to ordinary native builds and installers alike; splitting the
adapter or changing engine/structural behavior to satisfy a file-format limit is unnecessary.
The original C1128 failure is retained and the full Windows build is the validation boundary.
See [Microsoft's object-format option](https://learn.microsoft.com/en-us/cpp/build/reference/bigobj-increase-number-of-sections-in-dot-obj-file).


The installed smoke decodes the real logo and assistant-spinner SVG resources through both the SVG
renderer and the image-reader plugin. A nonempty window alone did not prove the image decoder was
bundled: the original macOS capture lacked its logo and logged unsupported image formats. Declare
Qt Svg as a direct app dependency so deployment sees the required module before plugin selection.
Keep that original capture and failure; the all-platform installed checks and visual review must
qualify the correction. The additional module is required by existing user-visible assets.


The shared root compiler policy disables Windows SDK min/max macros before any dependency headers.
The real provider build exposed the macros through a transitive include, breaking std::min and
chrono duration::max despite correct C++ calls. The same policy supplies MSVC UTF-8, exceptions,
standard conditional operators and extended object format to ordinary builds and installers.
Standalone Win32 source guards remain guarded for independent compilation.

An early native probe includes the actual SDK after standard headers and compiles/runs min/max,
numeric limits and chrono maximum calls under the production policy. On Windows, a deliberate
unguarded-SDK control must fail compilation. This uses no engine, GUI, service or network and runs
before the expensive build. The resource compiler fixture consumes that same policy.


The private Windows SDK include boundary also removes GDI's object-like ERROR macro before
product declarations or fit-status uses. Every direct SDK include in core, app and the process
guard uses that boundary; the early compiler check consumes the real status enum with both header
orders. Its declaration moves unchanged into an engine-independent public header, still included
by the original model header, so this check runs before acquiring the engine. This extends the shared native compiler policy rather than renaming the product status
or applying a platform-specific fitting result.


## System observer pipe transport

The FIRST scan-cycle observer keeps its existing newline framing, commands and Qt-thread callback
order. Its input adapter requires a real stdin pipe on every platform and is owned by the existing
observer receiver. POSIX uses socket notification. Windows uses
[PeekNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-peeknamedpipe)
and reads at most the bytes already available on the dedicated, single-reader stdin pipe. It does
not change the inherited pipe mode or create a reader thread. EOF stops notifications and
destroying the receiver removes them. This test-only transport is independent of the
installed application's --testmode qualification and does not change ordinary fitting controls.
A standalone real-Qt gate checks exact binary input across multiple chunks, EOF, invalid input,
receiver retirement and a still-open empty Windows pipe before building the full engine and app.
The retirement probe checks that Qt destroys the receiver's child and drops its queued delivery.
It writes the result and exits through the same boundary as the scan-cycle observer. The ordinary
application launch and shutdown checks remain part of installer qualification.


## Linux C++ runtime debug sections

The Linux installer strips debug sections from the staged libstdc++ with the
packaging toolchain. It keeps the deployed filename and symbolic links, and
replaces the staged file only after the strip succeeds. The executable ABI and
the existing license collection remain the same. Qualification uses the
ordinary offline and online installer checks with the smaller stage.


Installer CI can run Windows alone for diagnostics. The default matrix still runs all platforms,
and a Windows-only run cannot publish testing components or qualify a release.

## Apple Silicon installer template

The macOS distribution already targets arm64. When Qt Installer Framework
ships a universal template, select its arm64 slice with lipo before passing
the template to binarycreator. This keeps the downloaded Qt tools intact
and lets binarycreator attach its metadata to the smaller executable.
The archive step signs the final bundle, and the protocol and installed
application checks exercise installation, updating and removal.

**Amended 2026-12-12:** Qt replaced the 4.11.0 archives in its online repository with 4.11.1, and
the 4.11.1 macOS archive holds x86_64 binaries only. The installer must run natively on Apple
Silicon, without Rosetta (owner). macOS therefore stays on 4.11.0, downloaded from an unmodified
copy of Qt's file in the `edi-download` releases; its SHA-256 matches the pin Qt's own download
satisfied. Windows and Linux use 4.11.1.

Later the same day macOS moved to 4.11.1 as well: the public repository
[enhantica/third-party-builds](https://github.com/enhantica/third-party-builds) builds a static Qt 6.9.3 and,
with it, the Installer Framework tools for arm64 from Qt's published sources, each source pinned by its checksum.
The edi pin names that release's archive and checksum.

## Downloadable component compression

The online component repository uses Qt Installer Framework's normal compression
level 5. A comparison on the same Linux staging tree reduced its component
archives from 169.27 MB to 144.92 MB. The producer took about five minutes
instead of one minute on that machine. The internal offline installer retains
fast compression so its qualification build remains short.

The executable retains its generated build identity as bytes through native
linker elimination. ELF and Mach-O retain their compiler attributes, while
MSVC exports the marker from the executable. An early fixture generates and
links the real marker in a release build and reads it from the resulting binary.


## Optional assistant component

**Amended 2026-11-27 (ADR-0108):** the one checkbox becomes three optional components, ChatGPT, Claude and GitHub Copilot, each added or removed on its own; Claude's and Copilot's runtimes sit beside Codex's under `libexec/edi/`.

**Amended 2026-11-28:** every component row on the install page and the Change components page is built the same way,
so a new optional component (the voice model next) is one more row of the same kind. A row is a box named after its
component, with the component's own name and description (from `package.py`, shown as the box's tooltip) and its sizes
on the right. EasyDiffraction and the Maintenance Tool are ticked and fixed; the others are choices.
`component_list.qs` lists the rows in their order with whether each choice starts ticked (`componentRows`), and spacing,
sizes and descriptions follow that list. A new component adds its row to `AssistantForm.ui` and its entry to that list.

**Amended 2027-01-01:** one size beside a name did not say whether it was downloaded or needed on the disk, and the
rows stood closer on Ready to apply your changes than on Change components. Every component list (Install, Change
components, Ready to apply your changes, Ready to update) now has two columns, **Download** and **On disk**, headed in
the minor grey and right aligned, and the same rows: 32 px from row to row, a 16 px box, the name on the box's middle.

- The style sheet sets the text at 14 px on every page, whatever the system's own size is.
- Sizes have one decimal ("87.9 MB", "1.1 GB", "42.6 GB"), in steps of 1000.
- Download is the packed size in the repository (the Framework's `CompressedSize`). A part that is there already says
  "installed" in grey instead, also when it is about to be removed; an update downloads its new version.
- On disk is the unpacked size: from the installation's own record (`components.xml`) for what is installed, as the
  repository may hold a newer version, else the Framework's `UncompressedSize`. On Linux the Maintenance Tool's row
  adds the tool's own program, which no component holds (ADR-0109).
- The line under the heading adds up what changes: "516.6 MB to download, 1.1 GB on disk (42.6 GB available)", and ",
  377.3 MB freed" for what is removed. It follows the boxes at once. On Change components the line is empty until
  something changes and keeps its place, so the list never moves. The space available is left out on Ready to apply
  your changes, as Change components before it says it.
- A size that is not known is a dash, and the sum it belongs to is left out.
- The offline installer downloads nothing, so its list has the On disk column alone.
- A name too long for the page is shortened (Change components, Install) or broken (the summaries); a size never is.

The list is written once, in `component_list.qs`, which `package.py` puts into the control script and into the assistant
component's script: a tool of an older release keeps its control script and runs the newer component's script and form.
`tools/installer/button_frames.py` prints where the buttons and the rows stand, with the Framework's Qt alone.

The required EasyDiffraction component contains the application, Qt, crysta and the small process
lifetime guard. The separate AI assistant component contains the complete verified Codex runtime
under `libexec/edi/codex`, including on macOS where it sits beside the signed application bundle.
The installer ticks it by default (the command line installs it only when named), and it depends on EasyDiffraction. Users can select it during
installation or add and remove it with Maintenance Tool.

The choice is one checkbox, "AI assistant", on the installation folder page: under the folder and
the space line, after EasyDiffraction's and the Maintenance Tool's boxes (both ticked and fixed, each box's tooltip its component's
description), each with its sizes on the right, as the
update summary lists them; then the licence and, on Windows and Linux, the desktop shortcut boxes.
Every page and list orders the components EasyDiffraction, Maintenance Tool, AI assistant (their
sorting priorities 200, 150, 100). The optional voice input component (ADR-0107) follows as the last row,
"Voice input for AI assistants", on the same page and in the same Change components page, unticked, with sorting
priority 70. Every row is built the same way: a box named after its component (`<Row>Box`, `<Row>CheckBox`, its size
labels), whose name and tooltip are the component's own `DisplayName` and `Description` from `package.py`;
`component_list.qs` lists the rows in their order and whether each optional one starts ticked (`componentRows`). On Linux the tool's component carries only the installer runtime (ADR-0109), and the Framework
writes the tool from its own binary. In Maintenance Tool's Change components flow
it is a page of its own whose box shows whether the assistant is installed; Update has no such page and goes straight
to Ready to update, updating everything installed (owner, 2026-11-26). Ready to update lists the tool only when the update
changes it: with checksum updates (ADR-0106) it can stay unchanged while EasyDiffraction changes, or be the only change.
Ready to apply your changes lists what is added ticked and what is removed unticked, in one list, and its button reads
Apply. The Framework's component tree page
is hidden. With macOS accessibility on, a client asking the tree for its selected children crashed
the installer (edi #150): the Qt inside Installer Framework 4.11.0, the newest release, frees table
cells that its accessibility cache still holds, fixed upstream in qtbase after that release. One
checkbox gives the same choice without the tree. `tools/installer/a11y-check.sh` reproduces the
crash on a released installer and checks the built one, walking every page while a small client
reads every element (`.github/workflows/installer-accessibility.yml`). The installer and its
maintenance tool also carry EasyDiffraction's own bundle identifiers on macOS in place of the
Framework's placeholder, which crash reports and privacy settings showed.

## Download names and the macOS disk image

Installer downloads are named `EasyDiffraction-<version>-<platform>` with the platform
`macOS-arm64`, `Windows-x64` or `Linux-x64`, and `EasyDiffraction-Offline-<version>-<platform>` for the
offline kind (ADR-0106; up to 2026.11.31 they were `EasyDiffraction-Installer-<version>-<platform>` and
`EasyDiffraction-Installer-Offline-...`): a `.dmg` on macOS, the `.exe` on Windows, and on Linux a `.zip`
holding the `.run` beside its runtime libraries. The website still finds the older names on releases made
before each change. The disk image's volume is `EasyDiffraction Installer` and holds only `EasyDiffraction
Installer.app`; the branding licence the installer's icon asks for (BSD, its notice with the binaries) is
`Contents/Resources/BRANDING-LICENSE.txt` inside the app. `dmgbuild` writes its Finder window into the image: 400 by
272 points of content on a white background, as the website's, reading "Double-click to install" in the app's dark
text colour (PT Sans, `#333333`), the website's network (its two banks, at 0.42 of their size, in its light grey a
little stronger) in the top-right and bottom-left corners with three blue charges along its lines, two crossing in
the top-right and one in the bottom-left (`DiskImageBackground.png` and its `@2x` copy, written by
`disk_image_background.qml` from the website's `network.svg` and joined into one TIFF, which Finder needs to show the
sharper picture on a Retina screen), and the 96-point installer icon in the window's middle under the text. Finder
shows the picture the same in light and dark mode: it has no dark variant of a background, shows even a transparent
picture white (a macOS capture, 2026-11-26), and draws the icon's label black, which the window's settings can neither
recolour nor hide; a light background is what reads in both,
every bar off (toolbar, status, path, sidebar and tab bar), and the installer's icon as the volume icon.
A Finder whose tab bar the user turned on shows it in this window too: the window setting cannot override
it, so the window is tall enough that, under a tab bar (40 points), the space below the icon's label equals the
space above the text, about 36 points each (owner, 2026-11-27); without one the space below is 40 points larger.
The volume icon is
`.VolumeIcon.icns` with the volume's custom icon flag, both inside the image, so a downloaded image shows
it once mounted (on the desktop, in the Finder sidebar and in the window's title); packaging mounts the
image and refuses one without either. The image file gets the same icon on the build machine, but a file's
own icon lives in its extended attributes (a resource fork and Finder info), which an HTTP download does
not carry, so a downloaded image file shows the standard disk image icon until it is opened; nothing in
the file's bytes can change that, and no other route for a `.dmg` survives a browser download. Only a
different kind of file brings its own picture: an `.app` inside a `.zip` shows its icon once unzipped, and a
`.pkg` shows the installer package icon. edi keeps the disk image and puts its icon on the mounted volume.

## Look and wording

The pages follow the app's theme in light and dark: Installer.qss holds the app's colours and sizes
(gui-components' Colors.qml and Sizes.qml), filled in by package.py and applied to each page by
Installer.qs, since the Framework lets scripts reach the pages but not the window around them. The
window's background, header, step list and buttons follow the system palette, with the app's borders
as translucent shades (InstallerChrome.qss). The Framework's own text is replaced through an English
translation, ifw_en.ts: the window is "EasyDiffraction Installer" and the maintenance tool
"EasyDiffraction Maintenance Tool", never "Setup", and buttons read Back, Next and Browse… with no
arrows or mnemonic underlines. There is no Settings button. Cancel shows on Windows and Linux only:
Qt's macOS wizard has none and the Framework offers no way to add it; the window's close button
cancels on every platform. The installer's icon is the same art cropped to its visible pixels and
enlarged to a document icon's height, so it reads as large as the files beside it in a folder. The two components have independent
payload manifests and share the release version. Publication verifies the archives for both.

At startup, the desktop app uses its existing runtime manifest and executable checks to determine
assistant availability. When the component is unavailable, Preferences disables AI assistance and
the toolbar robot opens a message about installing it through Maintenance Tool. Without the voice input
component the message box's microphone opens the same message for it (`MissingComponentDialog`, one design for
both). Restart the app after changing the installed components. The web toolbar continues to describe the desktop app and
offer its download page.

The local IFW protocol test adds and removes the optional component without disturbing the
required application. Online qualification installs the actual application both ways and checks
that the selected runtime starts, alongside the usual calculation and rendering checks.


## Two-platform installer preview

An explicit preview publication can reuse already qualified Linux and macOS artifacts from
one completed installer attempt on the publishing branch. It verifies both platform jobs and
their testing repository and installer identities, then deploys those repositories through the
shared Pages publisher. A GitHub prerelease may attach those unchanged online installer ZIPs
after Pages is serving their components. The stable calendar release still requires one fully
qualified attempt on the default branch, including Windows.

The desktop download page labels each installer with its platform icon, supported operating
system and processor architecture. The initial targets are macOS 15 or later on Apple Silicon,
Windows 11 on x86-64, and Ubuntu 24.04 or later on x86-64. The macOS preview uses macOS 15
as its minimum because the bundled assistant shell declares that deployment target.


Calendar-versioned previews build macOS and Linux together and publish only to testing.
They allocate a preview number after the latest published stable version (ADR-0106). A published
preview holds its version tag. The app and installer carry the same version and the installed
smoke test compares them. Preview history remains separate from stable history.


The Windows dependency scan can resolve one DLL through both the staging directory and the
locked Qt prefix. Coalesce these paths only when the files have equal SHA-256 hashes and prefer
the staged copy. A same-name DLL with different bytes fails staging.


The Modern wizard uses the EasyDiffraction mark and a blue primary action. The previous
EasyDiffraction app supplies the ICNS and ICO artwork, and the branding repository supplies
the PNG. The app embeds the Windows and macOS icon and sets its Qt window icon on desktop.
Same-location updates go through Maintenance Tool. The protocol test upgrades the existing
installation and checks that an unrelated project file keeps its bytes.

- [EasyDiffractionBeta desktop icon sources](https://github.com/easyscience/EasyDiffractionBeta/tree/master/easyDiffractionApp/Gui/Resources/Logo)
- [EasyDiffraction branding](https://github.com/easyscience/assets-branding/tree/master/easydiffraction/icons)
- [Qt Installer Framework wizard configuration](https://doc.qt.io/qtinstallerframework/ifw-globalconfig.html)

## Installer appearance

The Modern wizard displays a transparent high-resolution wordmark in its
header. A blank subtitle preserves the header on every installer step and
keeps Qt from switching the page background. Leaving a page restores its
localized heading for the step list. The installer uses the platform window
palette for both dividers and aligns the wordmark with the step list. The
welcome page describes the application and links to its website. The folder
field and Browse button have the same visible height, with a macOS inset to
compensate for the native control offset.

The installer has its own icon, distinct from the app's so the two are not confused in a downloads
folder or the Dock: the app logo coming out of a flat isometric cardboard box, the logo about a quarter
hidden behind the box front (the approved sketch G1). `tools/installer/Installer.svg` is the source, drawn
within the usual icon margins; `Installer.icns` (macOS, 16–1024 px), `Installer.ico` (Windows, 16–256 px)
and `Installer.png` (the Linux and Windows window icon, 256 px) were rendered from it with Chromium and
resized with Lanczos filtering. The installer and its maintenance tool use it as their application icon,
the macOS tool's bundle taking the enlarged copy the installer has and the Windows tool's executable the
`.ico` written into it before signing (`windows_icon.py`); the installer also uses it as its window icon. The
app keeps the app icon, whose transparent canvas keeps the blue mark clear of the Dock's running indicator.

The running macOS application uses its bundle icon for the Dock.

`Installer.qss` takes every colour but the default button's blue from the system palette (`palette(window)`,
`palette(base)`, `palette(mid)`...), so the installer and its maintenance tool follow the system's light or dark
theme where Qt gives a dark palette (Windows 11, macOS). A second, dark sheet cannot be chosen at run time: the
control script's `gui` object is a proxy, not the wizard window, so a stylesheet set on it does nothing. In dark
mode the header shows the white wordmark, only where the pages turn dark: macOS's dark appearance and Windows 11's
dark app theme. Windows 10 (and Windows Server 2022) keeps a light palette in dark mode, as Linux does here, so
those show the normal wordmark (seen in the Windows dark-mode captures). The maintenance tool built on its own carries the same controller and sheet. The installers workflow's
`capture_pages` dispatch builds a small marker installer and saves every page of the installer and the maintenance
tool, on Windows in light and dark with its own app theme set, on Linux in light and dark (a KDE session's Breeze Dark
colours, which Qt reads from kdeglobals) under a virtual display, as a run
artifact. It also saves the states a walk does not pass through: the first page over an existing installation and
the same page after Install (it stays: the Framework's refusal is answered silently, as the page already says why),
the question Cancel asks, and a second installer's first page while another holds the lock (it asks to close the other installer and open this one
again, and offers only Quit: the Framework keeps Next disabled and a script cannot enable it).
Each picture shows only the window (and a pop-up over it).


## Offline installation with maintenance updates

Offline downloads bundle all components and use IFW's `--hybrid` mode. They embed the same
channel-specific primary and mirror repositories as online downloads, so the installed Maintenance
Tool can update or add components without manually adding a repository. Initial installation uses
the bundled payload. Offline packaging does not generate or publish an online repository.

The local marker-component protocol gate embeds its local fixture repository in the offline
installer and checks updates and optional-component changes without a temporary repository override.
This exercises the installed default configuration while keeping public servers out of the check.

- [Qt: offline installers and later updates](https://doc.qt.io/qtinstallerframework/ifw-offline-installers.html)


## One download file per installer

Each installer is one file that needs no unpacking. macOS: a disk image (`.dmg`) holding the installer app,
which carries the branding licence inside; the image is the download because a ZIP of an app needs unpacking first, and an image keeps
the signed app and the maintenance tool it carries intact. On release builds the installer app is signed,
notarised and stapled first, then the image itself is signed, notarised and stapled, and `spctl --assess --type
open` accepts it. Windows: the self-contained installer `.exe` itself, signed on release builds; it needs no
library beside it. Linux keeps a ZIP, because its `.run` installer needs the portable `installer-runtime`
libraries next to it. `installer.json` names the file as `download` with its `download_sha256`, the release tools
expect the download names above with `.dmg`, `.exe` or `.zip`, and each test installation
starts from that file (mounting the image on macOS). The download page links the new names and still finds the
ZIPs of releases made before this.


## Failed release runs leave no draft

A preview release reserves its calendar version as a draft before the installers are built, and a stable
preparation does the same. When the installers or the draft step of a preview run fail, or the run is
cancelled, the workflow's last job deletes that run's drafts for its source (`prepare.py --withdraw preview`),
so no draft such as `v2026.11.21` is left holding a number that is never published. A stable preparation that
fails after reserving deletes its reservation if it is still empty (`--withdraw stable-reservation`), and a
publication that fails or is cancelled before publishing deletes the release commit's draft (`--withdraw
stable`); running the publication again makes the draft again. Published releases are never touched.


## Component archives on release assets

**Amended 2026-11-28 (the owner):** each stable release attaches every component archive of every platform as its
own asset, `component-<platform>-<component>-<version><archive>.7z`, using only the characters GitHub keeps in asset
names. A release asset may be up to 2 GiB, so the 100 MiB limit that GitHub puts on files pushed to edi-sites no longer
caps an archive. Installers and installed apps keep their repository URLs.

The download site keeps only the small files. Per platform the release carries `repoindex-stable-<platform>.tar.gz`
with `Updates.xml`, every `.sha1` and `meta.7z`, and `redirect.htaccess`, rules written at the tag that edi-download
puts in the site's `.htaccess`. They answer a request for an archive the site does not hold with a 302 to
`https://github.com/enhantica/edi/releases/download/v<version>/<asset>`.
The version in the archive's file name names the tag, so an earlier release's archives resolve for as long as that
release exists. A component that did not change keeps the earlier release's version and archives, which the release
does not attach again ([ADR-0111](0111-updates-carry-only-changed-components.md)). A file the site holds is always served first. The redirect names github.com, never the signed address
GitHub forwards to, which expires.

No repository index lists a component whose archive cannot be fetched at that moment. The testing channel has no
route for the archives of voice input, Claude or GitHub Copilot yet: its repositories are still pushed to edi-sites,
which holds no file over 100 MiB, and testing archives are not redirected to release assets. So a testing online
repository withholds those three (`TESTING_WITHHELD` in `tools/release/promote.py`); the testing offline installer
still carries them. They join the testing repository once the testing channel has a route for them.

The `.sha1` files and `Updates.xml` are never redirected. Qt Installer Framework 4.11 downloads an archive from the
address its `.sha1` finally came from, minus `.sha1`, so a redirected `.sha1` makes it fetch the `.sha1` asset as the
archive and fail the hash check.

New installers list only `https://download.easydiffraction.org/` as their repository (`repository_mirror_bases` is
empty); the Pages site keeps the update feeds and the package index and drops `repository/`. A mirror with older
metadata would win: the installer keeps the higher component version, and it ranks 2026.11.31 above 26.17. Installers
already in use still list the Pages site and skip it once its `Updates.xml` is gone.

Rollback: releases no longer attach the complete `repository-stable-<platform>.tar.gz`, which would upload every
reused archive again ([ADR-0111](0111-updates-carry-only-changed-components.md)). The complete repositories are in
the publish run's `offsite` artifact (kept 90 days), the tree to serve when the redirects cannot be used.


## Test builds through the Maintenance Tool and the app

**Amended 2026-12-02 (the owner, 2026-11-29: "Include test builds").** A desktop installation can take test builds,
builds of `dev` made between releases, through the same update route as releases.

**One choice, two switches.** The Maintenance Tool's first page shows **Include test builds** under its three
choices, unticked by default and enabled only while **Update** is selected (the owner chose this layout, option A,
2026-12-02). Qt Installer Framework 4.11 lets a controller script place no widget of its own on that page, so the
box is drawn in the page's information label: the check box images the installer already uses, and a link that
toggles it, reachable by mouse, Tab and Enter. Screen readers announce it as a link, not a check box.
The app's Preferences, Updates, has the same switch with the same label. Both read and write one value in
`update-channel.ini` in the installation folder beside the Maintenance Tool. The value is `testing` when ticked
and `stable` otherwise. The app component migrates `update-channel.txt` from earlier installs before Qt IFW
replaces the payload (ADR-0106). Opening either control shows the stored value. A per-user installation can
write the file. An installation made as administrator cannot be written by the app, so there the app's switch shows
the stored value disabled, with a line saying the Maintenance Tool (which runs as administrator there) changes it;
the value is never stored anywhere else.

**What ticked means.** Ticked, the Maintenance Tool reads the testing repository as well as the stable one: its
controller script adds `repository/testing/<platform>/` on the download host as a temporary repository at start
(`installer.setTemporaryRepositories(..., false)`). An installer that bootstraps from testing configures its
Maintenance Tool to substitute the stable repository when the user turns testing off. The framework offers the
highest component version among the selected repositories. With testing on, the app reads
`releases/testing-v2.json`. That feed includes stable releases and test builds, so the app offers the newest
of either and identifies test builds in the update notice.
The Maintenance Tool switch applies to the graphical updater. Command-line runs use Qt Installer Framework's
repository options, so the installer transport check can supply a local repository before the first publication.

**No downgrade.** Unticking only stops reading the testing repository and feed. Previews add a sequence to the
latest published stable version ([ADR-0106](0106-versions-and-checksum-updates.md)). For example, 26.18.1 follows
26.18 and the next stable release, 26.19, supersedes it. Qt IFW can offer an older component when its content
checksum differs. Before the graphical updater resolves dependencies, its controller excludes candidates with a
lower version in the current numbering scheme. The checksum-based upgrade from `2026.11.x` still applies.

**Where test builds live.** A test build's changed component archives are assets of a **pre-release** in the public
repository `enhantica/edi-test-builds` (tag `v<version>`), named as stable assets are
(`component-<platform>-<component>-<version><archive>.7z`). The download host serves the testing `Updates.xml`,
every `.sha1` and `meta.7z` under `repository/testing/<platform>/` itself, and redirects an archive request to the
pre-release asset with the rules of the stable repositories (`.htaccess`, `.sha1` never redirected). With that route
the testing repositories list voice input, Claude and GitHub Copilot too; `TESTING_WITHHELD` goes. The changed-
components rule of [ADR-0111](0111-updates-carry-only-changed-components.md) holds: a component whose input identity
equals that of the latest test build or stable release keeps that build's version and archives (and their redirect
to `enhantica/edi` or `enhantica/edi-test-builds`) and is not uploaded again.

**Publishing and pruning.** `installers.yml`'s existing testing path publishes a test build: `publish_components` (and
`preview_run` to reuse a qualified run) on `dev`, all three platforms from one successful attempt, `channel =
'testing'` in its delivery step and `repository_paths.testing`; no parallel path is added. The publisher uses the
reviewed `crysta-sdk` environment to verify the uploads against the private Crysta source. It uploads the changed
archives to the pre-release, then has the download site rebuilt with the testing index and feed. A test-build
retry checks the existing pre-release's source and asset digests before resuming the site rebuild. Recovery
requires the Gatekeeper result from the same attempt as the recovered installers. After the download host readback
and Pages deployment succeed, `edi-download` prunes older pre-releases inside the same serialized publication
workflow. It verifies the active indexes and archive redirects over HTTPS and reads the immediate rollback indexes
from the parent deployment commit. It keeps both of their referenced releases, the two newest test builds, and
those builds’ recorded archive dependencies. It deletes eligible releases by ID and keeps their version tags.

**Signing during qualification.** Test builds on macOS use the release Developer ID and are notarised while the update
route is being qualified. Windows signing uses the release signer when sufficient capacity is confirmed. See
[ADR-0091](0091-code-signing.md) for the temporary signing policy. The installed macOS app is assessed and launched
after a Maintenance Tool update from a signed release.

**Docs.** The user page on installing and updating gains a short section on test builds: what they are, the
checkbox and the switch, and how unticking keeps the installed build until the next release.
