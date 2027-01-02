# Desktop installers

The packaging path consumes the qualified native crysta SDK, links the C++ application, deploys its Qt/QML
runtime, then wraps the result with Qt Installer Framework 4.11.1 (on macOS built from Qt's sources, see ADR-0071). Python is a build tool only.
The installed application includes its native assistant runtime and lifetime guard.

The `Desktop installers` workflow runs each platform independently and attaches installers plus the
installation logs, rendered application image and JSON check results. Its source input is an exact
crysta commit. All platform jobs use the locked workspace in `tools/installer/pixi.toml`. Its Qt and compiler pins
match the app workspace and are checked by `installer-check`. Host SDKs supply MSVC/Windows SDK
and Xcode; portable build/runtime libraries come from Pixi. Native compilation uses at most four jobs.


## Local Linux build

Download the crysta archive of the commit pinned in `pixi.toml` from its public release. This needs no login:

```sh
pixi run python tools/ci/crysta_archives.py desk linux-64
```

It puts the archive and its checksum into `build/crysta-sdk-archives`. To use archives from elsewhere, set
`CRYSTA_SDK_ARCHIVES` to their directory. The packager verifies
the qualification, source identity, binary hashes and compatibility with the installer lock.
The checkout of crysta's source below must be at that same commit; it is not compiled. That source is private,
so only people with access to it can build an installer. A missing or incompatible
SDK fails before configuration rather than falling back to an engine rebuild.

Install the locked toolchain, then build using that SDK:

```sh
pixi install --frozen --manifest-path tools/installer/pixi.toml
pixi run --manifest-path tools/installer/pixi.toml python "$PWD/tools/installer/package.py" \
  tools --output "$PWD/build/installer/ifw"
pixi run --manifest-path tools/installer/pixi.toml python "$PWD/tools/installer/protocol_check.py" \
  --tools "$PWD/build/installer/ifw/tools" --output "$PWD/build/installer/protocol"
pixi run --manifest-path tools/installer/pixi.toml python "$PWD/tools/installer/build.py" \
  --check-compiler --crysta-source "$PWD/../crysta" --work "$PWD/build/installer"
pixi run --manifest-path tools/installer/pixi.toml python "$PWD/tools/installer/build.py" \
  --crysta-source "$PWD/../crysta" --work "$PWD/build/installer"
pixi run --manifest-path tools/installer/pixi.toml python "$PWD/tools/installer/package.py" \
  package --stage "$PWD/build/installer/stage" --tools "$PWD/build/installer/ifw/tools" \
  --output "$PWD/build/installer/package"
```

Choose a fresh work/output directory for another build. The package directory's `installer.json` names
the generated installer and zip. Qualify it with:

```sh
pixi run --manifest-path tools/installer/pixi.toml python "$PWD/tools/installer/package.py" test \
  --installer /absolute/path/to/the/installer.zip --output build/installer/test
```

This installs into a path with spaces, removes development library paths, verifies installed bytes,
launches the real application with fresh settings, calculates the embedded ECHIDNA example, checks the
bundled assistant executable, captures a window and uninstalls. Catalogues are local fixtures; no login
or model request runs. Linux also checks every bundled ELF dependency. A failed dependency check
remains a failed qualification even if the application itself starts.

## Platform limits

Runs on `main` sign the macOS and Windows installers and notarise the macOS one
([ADR-0091](adrs/0091-code-signing.md)); pull request builds stay unsigned and macOS signs them ad hoc.
macOS targets arm64; Windows targets x86-64. Linux targets x86-64 and is qualified on
Ubuntu 24.04. The original bundled assistant package's `zsh` helper requires glibc 2.38; an app-only smoke on an older host
does not qualify that complete upstream runtime. The installer does not replace the
system C library or graphics drivers.

See [ADR-0071](adrs/0071-desktop-installers.md) for the deployment and qualification contract.

## Online qualification and initial testing publication

Each platform first qualifies the offline bundle, then generates an online-only bootstrap and tests
its ZIP against a local file repository. The final installer artifacts contain only that online ZIP.
Development component versions use `0.0.RUN.ATTEMPT`; published releases use their single
release-plan identity instead. Offline candidates remain local qualification inputs.

For a testing prerelease, manually run **Desktop installers** with
`prepare_preview_release` enabled. CI selects the next version, qualifies all three
installers, and attaches the online ZIPs to a GitHub prerelease draft. A
maintainer reviews and publishes the draft.

Every release carries all its files: the installers, the CLI ZIPs, the
wheels and a `SHA256SUMS` manifest of them. Each stable component archive is
its own asset, `component-<platform>-<component>-<version><archive>.7z`,
attached only by the release that changed the component: `components.json`
records each component's version and input identity, and a component whose
identity is unchanged keeps its earlier version and archives, so updates
offer only what changed ([ADR-0111](adrs/0111-updates-carry-only-changed-components.md)).
Per platform, `repoindex-stable-<platform>.tar.gz` holds what
download.easydiffraction.org serves itself: `Updates.xml`, the `.sha1` and
`meta.7z` files, and `redirect.htaccess`, the rules that redirect each archive
to its asset ([ADR-0071](adrs/0071-desktop-installers.md)). Before attaching anything, **Publish release** checks
the live host (`tools/release/redirect_check.py`): per platform, the first archive its `Updates.xml` lists must
redirect to exactly that asset and its `.sha1` must be served. It also checks that the addresses built into the
programs answer (`tools/release/address_check.py`): the example collection, the lessons and the update feeds. A
mirror that does not answer only gives a warning. The release plan and the nightly run make both checks too, and the
nightly fails on such a mirror (`--strict`). The complete
repositories are kept only in the publish run's `offsite` artifact, not on the
release. The Pages site keeps only the current
release's wheels next to the package index; older versions in the index link
their GitHub release assets.

Enable `publish_components` to deploy the qualified component repositories
under `repository/testing/<platform>/` and refresh the testing update feed.
This can run alongside draft creation. To deploy later, run **Desktop
installers** with `publish_components` enabled and set `preview_run` to the
calendar preview's installer run ID. CI reuses the qualified files. To attach
the installers of such a run to its draft without rebuilding, for example
after the draft step failed, run it with `prepare_preview_release` enabled and
the same `preview_run`. Publish the draft after the matching components are
available.

## Standalone CLI archives

Versioned desktop qualification also builds `edi` for each platform from the
same source and qualified static engine archive as the desktop and Python wheel.
The engine's accelerated math and OpenMP settings are shared. Packaging copies the
manifest-hashed runtime dependency closure, relocates the copies and includes their
locked-package licence notices. Windows uses the release DLL C++ runtime, matching
the SDK. There is no second standalone engine variant or engine compilation.
The CLI excludes Qt, Python bindings and the assistant.

CI unpacks each CLI ZIP, verifies its platform dependencies and embedded
release version, and refines a fixture project with the extracted executable.
Release promotion checks the ZIP checksum and qualification receipt. The
CLI ZIPs are separate GitHub assets and require no Pages component repository.

## Calendar release and update notes

The version is `YY.N`, the year's last two digits and a counter within the year (26.17, then 27.1),
ordered after the old `YYYY.MM.SEQUENCE` releases (ADR-0106). The component repositories are built with
`repogen --sha-update`, so the Maintenance Tool offers a component whose content changed, whatever its version,
and an update also replaces the Maintenance Tool on macOS and Windows. Merged PR titles describe the user
outcome and become the release notes. Exactly one existing scope label groups a PR into Added,
Fixed or Changed; the label does not select a semantic-version increment. A release from `dev` (ADR-0072
amendment) takes its notes from `docs/release-notes/next.md` instead: tasks add their lines there on `dev`, in the
form the notes are rendered in (`- Title `desktop` <!-- interfaces: desktop -->`, an optional `([#N](…))` link before
the tags), and the file is emptied on `dev` after the release. A missing, empty or malformed file stops the
preparation. A line without its own link takes the release pull request's number.

Use these workflows after the release source has merged to main:

1. Run **Prepare calendar release** on main. Inspect its prepared version, complete history and notes.
2. Run **Desktop installers** at that same source with `release_plan_run` set to the preparation run
   ID and `crysta_commit` set to the complete engine source commit. Leave `publish_components` off.
   All platforms must finish their offline/online installation, calculation, rendering, dependency
   and assistant-lifetime checks. Downloadable artifacts are online ZIPs; offline packages are
   qualification inputs.
3. Run **Publish qualified calendar release** on main with `installer_run` set to that successful
   qualification run. It promotes the exact artifact IDs without rebuilding, stages a matching GitHub
   draft, deploys component repositories and their history feed, then publishes the verified assets.

The installed app and its notes must match the prepared source/version/history. A failed job, expired
artifact, changed archive or stale release plan stops promotion. When one platform fails, use **Re-run
failed jobs** on the same run: the platforms that passed keep their artifacts, and promotion takes each
platform from the attempt that last ran it successfully (the version comes from the release plan, so it is
the same in every attempt). A calendar preview cannot be combined this way, because each attempt numbers its
own installers; rerun all native jobs there. The installed app's smoke run has two minutes and one more try
after a timeout. A publication retry reuses the same qualified files and matching draft, without replacing a
published identity.

The history feed and bundled notes share one source. Managed calendar installations check availability
independently of optional update notifications. The red Update button follows the existing unsaved-work
guard and starts the maintenance tool. On the updated app's next launch, What's new includes every
release since the user's previous version. Ordinary developer builds retain their git version.

Apps from 26.17 on read the history feed as `releases/stable-v2.json`, or `releases/testing-v2.json` on the testing
channel. The tools also publish `releases/stable.json` for 2026.11.x apps, whose update check drops a feed holding any
version that is not `YYYY.MM.N`: it keeps the old releases and adds only the newest `YY.N` release, under the alias
`2026.11.<31 + k>`, `k` being its place among the published `YY.N` releases (26.17 is 2026.11.32), with a first note
naming the real release. `tools/release/legacy_feed.py` checks it by the 2026.11 app's rules, and a feed it rejects
is not published. The apps fetch both feeds from the site that enhantica/edi-download builds for each release. It
writes them from the release's `release-history.json` asset with `legacy_feed.write_feeds`; the apps never read the
copies `distribution.py` writes. The testing channel has no feed on those bases yet, so testing-channel apps find no
update there (ADR-0106).

## Python preview distribution

Each versioned native build also produces a CPython 3.12+ stable-ABI wheel.
The wheel uses the same release version and native engine as the standalone
CLI and includes the JavaScript needed for offline reports. Qualification
installs the wheel in a fresh virtual environment beside the NumPy that
`tools/installer/wheel-requirements.txt` pins by checksum (the nightly CLI build takes the newest one),
then checks the import, command line, refinement and offline report. Linux retains
a private static C++ runtime with hidden symbols and rejects a dynamic libstdc++ dependency.
Qualification preloads the OS C++ runtime and exercises real calculations with both
PyZMQ import orders, so loading in a notebook process is covered separately from a clean import.

The preview and stable GitHub release jobs attach the qualified wheels as
individual assets. The docs build generates a static Simple API index from
published GitHub release assets, linking the original wheels by SHA-256.
See the Python setup page for the Pixi and pip routes.
