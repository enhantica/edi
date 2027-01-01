# ADR-0072: Calendar releases and application updates

## Status

Accepted for implementation. Its version scheme, `YYYY.MM.SEQUENCE`, is superseded by
[ADR-0106](0106-versions-and-checksum-updates.md): releases are `YY.N` from 26.17, ordered after the old ones by one
key, and updates are offered by content checksum. The rest stands; where it says calendar version, read release
version.

## Context

The application currently derives its display version from git. ADR-0067 supplies What's new from a
dated, handwritten website changelog and records the last day shown. ADR-0071 introduces native
installers and online component repositories. The Updates controls in Preferences are placeholders.
Diffraction-lib demonstrates deriving release notes from merged PR titles and grouping them by labels.
Scipp demonstrates calendar versioning accompanied by an explicit compatibility policy.

## Decision

*Superseded by ADR-0106 (`YY.N`):* use `YYYY.MM.SEQUENCE`: a four-digit year, release month and zero-based release
sequence within that month. For example, `2026.11.0`, `2026.11.1`, then `2026.12.0`. Every release in a month advances the
sequence, regardless of its contents. Release automation chooses the next unused version from the
release calendar and existing releases; rerunning the same release must not create another version.
Use the same release identity in the app, installer, component repository and GitHub release.

Merged PR titles describe outcomes for users and become release-note entries. Scope labels group
notes into Added, Fixed and Changed; they do not select major, minor or patch increments. Internal
coordination identifiers and implementation-only titles do not belong in public release notes.

The same versioned release notes supply the application's What's new popup. An upgrade shows the
changes after the user's previously used release through the current release, including intermediate
releases when versions were skipped. Reuse the existing popup and its navigation rather than creating
a competing viewer. This supersedes ADR-0067's date cursor and handwritten source for release notes;
the transition must preserve its accessible presentation and manual access.

An installed desktop app checks release availability in the background independently of Preferences.
When a newer release is available, show an Update button with a red border/text and a light red
background in the light theme, with an appropriate dark-theme counterpart. Preferences control
optional notifications, rather than whether the button can learn about an available update. Updating
uses the installed maintenance tool and preserves the existing unsaved-work close flow. After the
updated application starts, show the relevant What's new entries.

GitHub Releases hosts the downloadable online installers. GitHub Pages hosts the separate per-platform
repositories (`Updates.xml` and component archives). Each installer embeds its platform repository URL.
The release page is not a replacement for that repository. Initial publication uses the testing channel;
production publication follows successful platform qualification. Offline installers remain test inputs.

Calendar versions imply no API or project-file compatibility promise. The project schema keeps its
own version. Release notes explicitly identify breaking changes and migrations; a newer date does not
substitute for testing.

## Validation

Check month/year transitions, multiple releases in a month, retry identity and version ordering.
Verify that notes use merged PR titles, labels only group entries, and skipped versions contribute
all relevant notes. Exercise update checks with notifications disabled, unavailable/malformed feeds,
installation/update failures and unsaved work. Use local recorded inputs in tests. Verify the button
and release popup in both themes. Publish a release only after the installer and its component
repository have passed the platform checks.

## Sources

- [Scipp versioning and deprecation policy](https://scipp.github.io/about/about.html)
- [Diffraction-lib release drafting](https://github.com/easyscience/diffraction-lib/blob/master/.github/workflows/release-notes.yml)
- [Qt Installer Framework package versions](https://doc.qt.io/qtinstallerframework/ifw-component-description.html)

## Deterministic release planning

`tools/release/plan.py` takes recorded merged PR metadata, an explicit included-commit set and the
published version history. A PR contributes only when its merged commit is included. Existing scope
labels group titles; automation does not silently invent a scope, edit a title or include an unmerged
PR. Reject empty releases, duplicate identities, ambiguous labels and backwards calendar movement.
A retry of an already published source commit reuses its original identity and notes, even in a later
month. Numeric ordering applies to release sequences, including sequences above nine.

The versioned history has schema `edi.releases/1`. Both GitHub Markdown notes and the application's
release-range selection consume these recorded entries. Release preparation and publication remain
separate: creating a plan does not tag, publish, merge or alter an online component repository.
Its one change on GitHub is the version reservation described below.

A version is reserved when it is chosen, for previews and stable releases alike. Stable releases
keep their calendar counter and previews advance a separate sequence after the latest published
stable version (ADR-0106). Each reservation is a draft release
at the source commit, named `edi VERSION`, whose text is only the release date as a hidden comment
(`<!-- edi release date YYYY-MM-DD -->`). Publication keeps that comment under the notes, because no
GitHub field records the date (`created_at` is the source commit's). Other allocators in the same
channel see the draft and skip the number. A retry of the same commit in the same channel finds it and keeps its version
and recorded date. A reserved or reused draft must be the first release with its tag, otherwise it
is deleted and the next number taken; this also settles a creation whose response was lost.
GitHub's release list can lag a moment behind a draft just created, so the check reads the list
again with `Cache-Control: no-cache` until the draft is in it, with up to three minutes of retry pauses.
The installer workflow uses its edi
Contents write token to reserve, attach and withdraw preview drafts. The release API exposes drafts
to credentials with push access. If the draft never appears the run stops and the next run can reuse it. A
source already published in the channel is refused rather than rebuilt under a new number.
Publication fills in the reserved draft's notes; a reservation made for another commit or date refuses. An
abandoned reservation leaves a gap in the month's sequence, which is harmless.

Release builds supply `EDI_RELEASE_VERSION` to the existing C++ version generator; ordinary developer
builds keep their git-derived identity. The installer source-build driver accepts the same version.
Validate the calendar syntax before generating C++ and fail configuration on invalid input. Release
preparation must pass its single selected identity to both the app build and component packaging;
a GitHub tag alone does not override a reused build directory's explicit version selection.

## Desktop update interaction and history transition

A managed numbered native release discovers its installed maintenance tool relative to the application.
It checks the small release-history feed at its start and every hour, independently of notification
preferences. Requests have a timeout and a one-MiB limit; malformed metadata tries the configured mirror.
The feed cannot supply an executable path or command. Developer and browser builds do not launch a
native updater. Test mode suppresses automatic checks.

Preferences controls optional notifications and offers Check now with a visible result. The red toolbar
button remains available with notifications disabled and has explicit light/dark palettes. Updating
first runs the existing project/text/tutorial save-or-discard guard. Cancellation leaves the app open;
a maintenance-tool launch failure also leaves it open with an explanation. Only a successful launch
allows the existing application shutdown and assistant lifetime guard to finish.

Each installation has one launch owner in the user's local application data. On Linux and macOS,
the detached launch inherits the short launch lock and takes a process-owned file lock before exec.
The launch lock closes on exec and the tool's lock ends when the tool exits. On Windows, process
creation puts the tool into a named job that stays alive until the tool exits. The job lets the tool's
children start outside it, just as child processes on Linux and macOS do not inherit the tool's lock.

A reopened app can see this ownership even if the app that started the tool was interrupted. New
launches need no PID receipt, and no launcher remains running from the app executable while the
updater replaces it. The app still honours live PID and creation-identity receipts from older
versions. Once the tool exits, both launch actions are available again.

Release preparation supplies the bundled version history through `EDI_RELEASE_HISTORY`. The existing
What's new viewer uses a numeric release cursor for that history, retains its dated cursor for legacy
builds, and includes skipped releases through the running version. The first numbered upgrade from a
legacy dated installation shows numbered history; a fresh install records its current release without
an automatic popup. Manual access and Show all changes remain available. Release titles are escaped
before Markdown display.

The read-only Prepare calendar release workflow collects the latest published history asset and only
merged PR metadata whose merge commit is in the candidate's ancestry range. The first calendar history
starts at the existing main commit recorded in `data/releases.json`; older dated notes remain available
in legacy builds. Authentication/server errors do not become an empty first-release history. Prepared
artifacts contain the chosen release, complete history and Markdown notes; no tag or release is created.
Installer jobs run these offline release-policy fixtures and the engine's small native portability
fixtures before the full source build.

Prepared release metadata must agree on source commit, calendar identity and complete history before
compilation. Application and installer packaging share these inputs; packaging refuses mismatched
staged metadata. Installed application qualification records the actual compiled version and SHA-256
of its bundled history, which must match the prepared inputs. This checks what was installed rather
than relying only on filenames or workflow environment variables.

Native qualification can consume the successful preparation run only when its workflow identity and
source commit match the current build. Download the immutable artifact ID after checking attempt,
expiry, size and exact bounded regular members. Version/history inputs are then shared by the app,
offline qualification and final online component repository. A prepared candidate uses stable URLs
but is not automatically published. Ordinary development jobs use testing URLs and unique test versions.

Artifacts include the workflow attempt in their names, so retries retain previous evidence. Testing
publication requires all platform repositories from the same attempt; rerunning only failed jobs
cannot silently combine different qualified sets. After all native jobs pass, a separate job retains
the exact prepared inputs for later promotion. Production publication remains a separate operation.

## Promotion and publication

Publish qualified calendar release is a separate, manual, main-only workflow. It promotes immutable
artifact IDs from a successful main qualification attempt, without rebuilding. Every native platform
and retained plan must have succeeded in that same attempt. Check ZIP hashes, platform/stable URLs,
source/version/history identity and actual installed application receipts; all platforms must build
the same complete crysta commit. Validate Qt component identities and original archive checksums.

Publication first creates or reuses a matching GitHub draft and uploads only missing, byte-identical
assets, without clobbering. Drafts are found by listing releases and handled by release ID, since
GitHub's tag route answers for published releases only. Existing tags, differing notes/source/asset digests and stale histories
refuse publication. The tested repositories and matching release-history feed deploy together under
the shared Pages publication lock, preserving docs, web app and existing archives. Only then is the
verified release made public. An interruption leaves a retryable draft rather than regenerated
component archives. Documentation publication preserves the release feed as well as all other reserved
roots. No production release is dispatched from an unmerged feature branch.

References: [GitHub artifact downloads](https://docs.github.com/en/rest/actions/artifacts#download-an-artifact),
[release creation](https://cli.github.com/manual/gh_release_create),
[asset upload without clobber](https://cli.github.com/manual/gh_release_upload).

Both the ordinary developer app builder and the installer builder explicitly declare their selected
version and history on every configure, including the empty developer version. These values join the
ordinary build identity. Reusing a cache after a failed or manually numbered build cannot silently
retain a previous release version or a different bundled history.

The ordinary incremental web builder also declares its empty developer version and default history
on every configure, matching the ordinary native builder. It cannot inherit a manually selected
numbered release or another history file from an earlier CMake cache.


## Notifications and preview updates

An installed app checks at startup and hourly while open. The notification preference controls
automatic prompts. The red Update control at the bottom left remains available whenever the
app knows about a newer release. It opens the same release-notes dialog as a manual check or
an automatic prompt. The existing unsaved-work guard still owns the transition to Maintenance Tool.

Calendar previews install a testing channel marker. They read a separate release feed published
atomically with the tested component repositories. Their notes describe the candidate, and their
bundled copy supplies What's New after installation. Stable releases continue to use the
source-bound history generated from merged pull requests and the stable feed.

## Testing release drafts

The draft job uses the configured release credential because GitHub requires
workflow write access when the qualified commit changes workflow files. Scope
the credential to contents and workflows write on edi when using a fine-grained
token. The checkout and artifact download use the read-only workflow token.

A calendar preview builds the online installers for Linux, macOS and Windows.
After qualification, CI creates a GitHub draft marked as a prerelease, reserves
the calendar tag and attaches the verified installers. The draft uses the
release notes embedded in the installers. A retry of the same version, source
and notes can replace an installer in the draft after qualification. Published
releases keep their verified assets. A maintainer publishes the draft after
review. GitHub generates the source archive links from the tag upon publication.

Testing components are published separately to the public Pages repository
under `/edi/repository/testing/<platform>/`. Previews read
`/edi/releases/testing-v2.json`, and `testing.json` stays for apps up to 2026.11.31. Publish the matching component repositories
before making the corresponding installer draft public.

Every installer or release publication checks the assembled site: each
platform repository must offer exactly the version its channel's feed
advertises. That refuses diagnostic components over a calendar feed, a single
platform ahead of the others and stable components without their feed.
Recovering a retained run uses the newest attempt in which every platform's
installer job succeeded and every artifact is still kept, takes the calendar
identity from those artifacts and never combines attempts. Only calendar
previews can be recovered.

## Public release notes

The public documentation renders published GitHub release descriptions at
build time, newest first, with a prerelease label when applicable. Each stable
release publishes the documentation built from its tag
([ADR-0065](0065-public-site-and-contributor-docs.md)). Draft descriptions are excluded.

Each new note declares at least one affected interface. Set one or more
`🖥️ desktop`, `🌐 web`, `🐍 py`, `📦 cli-py`, and `⌨️ cli` labels on its
PR. Two labels stand for several: `🪟 app` for desktop and web, and `🌍 all` for
all five. They are expanded when the release is planned, so a note, its history
entry and the website always name the interfaces themselves, and labels that
overlap (`🪟 app` with `🌐 web`) name each one once.
This is independent of the scope label that selects Added, Fixed or Changed.
The release plan copies the interface identifiers to history and renders them
as short inline-code badges after each note on GitHub. A hidden Markdown marker lets the docs replace
those badges with matching icon pills. Older notes without interface metadata
remain readable. Scripts and notebooks share the Python API. Preview notes
carry the same identifiers in their source JSON.

Managed desktop installations offer **Open Maintenance Tool** under
Preferences → Updates. Launching it uses the same unsaved-project flow as
starting an update. The missing-assistant dialog links to that tab so users
can add the component from the Maintenance Tool.

## Amendment: one notes file for releases from dev (2026-12-01)

Since [ADR-0115](0115-long-lived-dev-and-stable-main.md) a release reaches `main` as one pull request from `dev`, so
notes taken from merged PR titles shrink to a single line such as "Release 26.18". For 26.18 the GitHub release text
was replaced by hand with the approved notes, while the installers bundled the generated ones, so the website and the
app showed different notes.

From 26.19 a release from `dev` takes its notes from one committed file, `docs/release-notes/next.md`, written in the
same Added, Fixed and Changed groups and interface tags as today's notes. The release plan reads that file instead of
the PR titles when the merged PR comes from `dev`, refuses an empty or malformed file, and records its notes in the
versioned history. Every reader then shows the same text: the GitHub release, the website's release page, and the
application's What's new popup, which reads the history bundled into the installers. After a release the file is
emptied on `dev` for the next one. Single pull requests into `main` still use their titles.

From 26.21 a release with the file takes its notes from the file alone. The 26.19 release listed every note twice
and added a pull request title to Fixed, and its test build 26.19.1 offered every change of 26.19 again, since a test
build took its notes from a file last written for 26.19. So with the file in the release no pull request title becomes
a note; only a release without it, a fix straight into `main`, still takes its pull requests' titles. Preparation and
publication refuse a body with a repeated note or a note over 160 characters, its own pull request link not counted. A test build lists the file's notes that the newest release tag's copy of the file did not
carry, or one line saying users see no change, and `data/installer-preview-notes.json` is gone.

From 26.21 the notes are short, since the app shows them in its update window and in What's new: `next.md` has at most
60 lines, one for each thing a user meets, and only the sections Added, Changed and Fixed
(`tools/checks/release_notes.py`). The app shows the notes that name it: `desktop` in the desktop app, `web` in the
browser, and those older ones that name no interface. A section left without a note is not shown, nor is such a
release. Code between backticks is drawn in the code font, `<sub>` and `<sup>` pairs as indices; anything else in a
note is text.
