# 0083. edi builds crysta's SDK in its own CI

- **Status:** Accepted; points 1 to 3 and 5 superseded by [ADR-0148](0148-crysta-built-in-its-own-public-repository.md)
- **Date:** 2026-11-10
- **Implementation:** 🟡 Shared production and native consumers implemented; Windows and final consumer qualification pending
- **Priority:** High
- **Amended by:** [ADR-0148](0148-crysta-built-in-its-own-public-repository.md). The public crysta repository builds the
  archives and edi takes its releases. The workflows named below as their producer are gone from edi.
- **Supersedes:** ADR-0017 (edi consumes crysta as a pinned, prebuilt C++ SDK)
- **Forward constraint (binding on new features):** an edi job or product that needs crysta takes the archive of the
  pinned commit from its public release and reads the source only through `.github/actions/crysta-source`.

## Context

edi went public, and its release has to be reproducible by anyone who can read crysta's source. Under ADR-0017
crysta's own CI published a `build-<sha>` prerelease per tested commit, and edi pinned one build per platform by
tag and sha256. Every edi job then needed a token that reads crysta's releases, an update workflow moved the pin,
and a paired branch had its own resolution rules. The owner decided on 2026-11-10 that edi's public CI builds crysta
itself, that the builds are attached to the edi release and used by every edi product, and that crysta's headers and
build logs may be public.

## Decision

1. **One pin, a commit.** `pixi.toml`'s `[activation.env]` holds `CRYSTA_COMMIT`, the crysta commit edi builds.
   `pixi run crysta-sdk-pin <sha>` moves it; `--check` proves exactly one well-formed pin.
2. **Built once per commit.** `.github/workflows/crysta-sdk.yml`, a reusable workflow, checks crysta out at the
   pinned commit with the app's read-only token, runs crysta's own `sdk-pack` (build, tests, headers, static
   library, CLI and the fingerprint manifest) for Linux x86-64, macOS arm64 and Windows x64, and caches the SDK under
   the exact platform, source and producer-recipe identity described below. A complete qualified archive cache hit
   skips compilation.
3. **Every job uses it.** Each workflow runs the crysta-sdk job first; a consuming job restores the archives with
   `.github/actions/crysta-sdk`. `tools/ci/crysta_sdk.py fetch` unpacks the SDK and checks it against the
   environment as before (I25). A job that needs the source, for the corpus and reference readers, the
   ThreadSanitizer tree, the web build or an installer, fetches it itself with the app's read-only token
   (`.github/actions/crysta-source`); `tools/ci/crysta-src.sh` exports it from that checkout. Desktop installers, native CLI and Python wheel consume
   that qualified native SDK. The web target compiles the same source with its own Emscripten toolchain and
   compiler cache; native machine code cannot serve that target.
4. **Attached to the release.** The publish job attaches `crysta-sdk-<sha>-<platform>.tar.gz` for each platform to
   the edi release, beside the products built with it.
5. **Retired:** downloading crysta's `build-<sha>` releases and pull-request packages, the crysta-sdk update
   workflow, the pin-currency check and paired-branch resolution.
6. **At a desk** an SDK is packed from a crysta checkout (`pixi run -e cpp-ci sdk-pack <sha> <platform> <dir>`)
   into `CRYSTA_SDK_ARCHIVES`, or used directly with `CRYSTA_SDK_DIR`.

## Consequences

- Building edi needs read access to crysta's source and nothing else of crysta's.
- The first job of a run at a new crysta commit pays crysta's build and tests once per platform; later jobs and
  runs at that commit reuse it.
- crysta's CI no longer has to publish builds for edi; its own tests stay its own.
- Windows SDK production and its installer consumer use the same archive contract as Unix. Their actual
  platform qualification must pass before the shared candidate ships.

## Alternatives considered

- **Keep crysta's published builds (ADR-0017).** Needs a private token in every edi job and a second release
  process in crysta; rejected for the public repository.
- **Compile crysta inside every job.** No reuse between jobs, and each job would pay crysta's build; rejected.

## The source is neither stored nor printed

crysta is private and edi's CI is public: anyone can download an artifact or a release and read a log, and a fork's run
can restore a cache of main. CI therefore keeps built crysta only.

1. **One way in.** `.github/actions/crysta-source` fetches one commit into the runner's temporary folder with a token that
   reads crysta's contents and nothing else, refuses another commit, passes on nothing a child process prints, and
   writes the lists the checks read beside the checkout: the Git blob id of each source file, the SHA-256 of each line a
   person wrote in it with its mark and length, the blob ids of what edi publishes itself, and what the SDK carries. The
   recorded data among crysta's tests, its lock and its licences are listed as whole files only: single lines of them
   recur in any tool's output. What edi publishes is its commit, not the working folder, the public sample
   collection `edi-data`, and the gui-components commit the app ships unmodified (ADR-0015); their files and lines are
   not source. A public dependency whose files a stored artifact carries joins that list, so a short line it shares
   with crysta is not read as crysta's. crysta's own checks read its history, so their jobs
   fetch every branch and tag beside the commit, as crysta's CI does; the lists hold the lines of the commit and of
   those edi pins, and such a job prints what each check found, and the end of a check's output only when it failed
   with no finding.
2. **Two phases.** Before the fetch each script of the job names `shell: bash`; no crysta file exists yet. After it every
   script runs under `tools/ci/public_log.py`, a local action's scripts too. It withholds a source line from standard
   output, standard error and the step summary and runs nothing when the lists cannot be read. A line is found alone,
   after a compiler's gutter, pytest's markers, a diff's sign or a timestamp, inside a quoted or escaped value (JSON,
   XML, HTML), and as a part of 24 characters or more within a longer one, unless the part is a single name, a web address or
   command-line options alone. A setting's value is listed as a line too, whole, unquoted and item by item, each where it
   has more than one word, since a tool that reads a settings file prints it without its key. One plain
   word alone is not listed, nor a CSS media query, which every MkDocs Material page carries. The fetch proves the
   filter before any later step.
3. **One way out.** A job with the source stores only through `.github/actions/store`, which checks the path it stores and
   nothing else. `tools/ci/stored_source.py` compares every file and every entry of a container as the container has
   it: two entries of one name are both read, a link is what it names, and a container it cannot open refuses. It knows
   a container by its first bytes. A file edi publishes itself passes by its blob id, and a third-party package by the
   SHA-256 that edi's committed pixi locks name. Diagnostic artifacts withhold a quoted line instead (`withhold`).
4. **The SDK** may carry crysta's public headers, the owner's one exception (2026-11-25): built artifacts include them, no
   other source. `tools/ci/sdk-members.txt` names the members. A header passes only in an archive whose name, manifest
   and listed commit agree, and only as that commit's own file of that name under `include/`. The CMake configuration file
   is built from two files of that commit and may hold source lines of theirs. The record of the public
   Python names is generated (`tools/ci/crysta_sdk.py surface`): the schema, the direction and the names with their members,
   which is what the superset gate reads, and it passes only as made from that commit's own record. Every other member
   is checked like any file.
5. **Installers** are read from their bytes (`tools/ci/installer_content.py`), on every platform: each resource and
   archive, with no stretch left over. Only macOS opens its disk images; `tools/installer/packed_source.py` checks their
   files, links and extended attributes and the lines of text anywhere in the unpacked image where they are made, and
   writes a receipt of their SHA-256 and the crysta commit. An image without one is refused.
6. **Publishing** checks the published folder itself, right before, in a step that always runs: the site, the release's
   assets and their copies, the draft's installers and the released web app. What was made by another commit of edi, or
   kept from an earlier deployment, is compared with every crysta commit edi's history has pinned, with those its
   receipts name, and with those the site itself records (`crysta-commits.json`, written by each of its publishers;
   no component owns it, and an assembly that loses it refuses).
   A publishing step runs only after a check that passed, and where the check ran.
7. **Caches.** `tools/ci/ccache_entries.py` reads every file in a compiler cache as it will be saved, restored or new, and
   deletes an entry that quotes a source line or cannot be read and any file that is neither an entry nor ccache's own;
   a folder it cannot list refuses the save. The browser toolchain is installed and kept before the source is on the
   runner. Each cache is restored and saved at its own path under its own keys, and the keys are new, so nothing from
   before these checks is restored. Only a run on `dev` saves one (ADR-0147).
8. **The policy.** `tools/ci/source_publishers.py`, part of the lint job, reads the workflows and follows the local actions
   they use with their inputs: the two phases, the check before each publishing step, the table of caches, the retired
   prefixes and the table of what a job without the source publishes, each by its whole name. The store and source
   actions are held to their reviewed form by a digest. A new cache or publisher is a change of its table.
9. **The export** of the source (`tools/ci/crysta_source_export.py`) judges the whole commit before it writes: every name
   must mean the same file on every platform, and a link must name a file of the commit along its own folders.

## Shared production and exact artifact transfer

This section describes how edi's CI built the archives until ADR-0148 moved that to the public crysta repository.

The producer is only called, with the crysta commit as its input; a person runs it by hand through
`crysta-pin.yml`, for any crysta commit. Its resolving job records the engine pin and hashes what decides an
archive's bytes before the platform jobs queue: the compile, pack and record scripts, the Pixi launcher, the
WebAssembly toolchain script, edi's locked `app` packages for linux-64 (wasm32 and linux-64-tsan compile in that
environment, not crysta's), and the SDK
workflow without its comments, step names, time limits and the steps that only fetch, set up, cache or hand files on
(`tools/ci/crysta_archives.py`). Editing those leaves the recipe alone, so it builds nothing again; a full set of
archives takes hours (macOS about 2.5 h on 2026-12-18). Identical platform, pin and recipe requests serialize, then
look for a qualified archive. The pin identifies Crysta's source tree, pack options, Pixi launcher version, frozen
package lock and qualification code. Each platform job adds its runner image revision to the recipe, including the
selected Xcode and macOS SDK build or MSVC toolset and Windows SDK where applicable. These are native inputs outside
Crysta's lock. The exact platform, pin and resulting recipe identify both the archive cache and the artifact index.
Changes in edi's consumer locks require a fresh ABI check on the qualified SDK, including cache and artifact hits.

Every consumer within a workflow downloads that run's uploaded SDK artifact through the existing
crysta-sdk action. A cache eviction after production therefore cannot break inter-job transfer. Release
publication downloads SDK artifacts from the exact qualified installer run already admitted by promote,
rather than asking for whichever matching cache remains. Both cold and warm producers require nonempty
SDK and checksum files and verify the archive checksum before an error-on-missing upload. The SDK reader continues its manifest,
qualification, binary hash and ABI checks; archive transfer does not substitute for them. This extends the
original producer/action/publish paths together. Consumer workflows call the shared producer before their
builds. The diagnostic entry produces SDK artifacts; it does not itself publish or dispatch products.

**Across branches (2026-12-02).** A cache is read only from its own branch and the base branch, so a pull request into
`main` rebuilt the SDK a `dev` run had built for the same commit an hour earlier (about 25 minutes per platform, release
26.18). Each SDK build therefore also uploads `edi-crysta-sdk-index-<platform>-<commit>-<recipe>`, the producer record
alone; on a cache miss the build job looks that name up across the repository's runs (`tools/ci/crysta_sdk_reuse.py`),
downloads that run's SDK artifact and verifies the commit, platform, recipe, archive digest and qualification counts
before it skips the build. A missing or invalid archive goes through the normal build. The index artifact is kept and deleted with its SDK (`tools/ci/branch_artifacts.py`).

The owner chose one native SDK variant per platform for desktop, CLI and Python. The existing standalone
builder's separate lean engine compilation is retired: native consumers align link/CRT settings and package
the required accelerated-runtime closure from that SDK. The existing protection against a Python process's
already loaded C++ runtime remains. Target-specific WebAssembly compilation remains necessary. The
packaging implementation and its pending qualification are detailed below.


The pinned archive reader additionally binds the extracted manifest's source and platform to the requested
pin/platform before recording its cache marker. A correctly named archive containing another qualified,
self-consistent SDK is refused. Explicit diagnostic SDK-directory checks retain their existing ability to
admit a qualified candidate outside the pin; they are a different, declared input boundary.


## Shared native packaging inputs

The SDK producer qualifies Windows x64 in addition to Linux x64 and macOS arm64. Its Edi checkout
contains the producer recipe and tools; engine tests and corpus come from the exact pinned Crysta
checkout. Excluding Edi docs/tests from that producer checkout also avoids Windows reserved fixture
paths without changing the engine qualification inventory. Windows uses native MSVC inspection,
release DLL CRT, real .lib/.exe paths and the manifest-hashed transitive DLL closure. Unix keeps
its existing accelerated SDK settings. WebAssembly remains a separate target/toolchain.

Installers acquire the SDK against tools/installer/pixi.lock, including its deployment target,
and require the source export's commit to match. Desktop, native CLI and Python wheel link that
same qualified archive; neither installer nor CLI configuration builds Crysta. A newer compatible
macOS deployment target may consume an older SDK minimum; ABI package versions/builds still match
exactly. Imported MSVC packages refuse an older compiler or a different CRT mode.

The standalone dependency inspectors now live in native_runtime.py, shared by CLI and wheel
packaging. The runtime copier accepts only manifest-hashed SDK files, follows ordinary and delayed
dependencies transitively, relocates copies and verifies the extracted closure. It never patches
the SDK itself. Linux links the wheel's C++ runtime statically with hidden symbols as before;
OpenMP and vector math remain enabled. Windows carries its CRT DLLs beside the executable/module.
Actual platform packaging and co-resident Python-runtime checks remain required before shipping.

SDK compilation also restores ccache before installing the producer environment, preserving the
existing binding needed by corpus-policy hooks. The object cache is scoped by platform and actual
engine lock; ccache checks the compiler and full inputs before reuse across source pins. Artifact
cache hits still skip compilation entirely. Installer candidate builds run on an allowed PR merge
ref when it becomes ready, rather than pushing an arbitrary branch into a main/PR-only protected
environment. Main pushes and explicit diagnostic dispatch remain available. No publication input
is enabled by the candidate build.


## Native Edi artifacts within one CI run

The existing edi_native.py transport is brought onto this SDK contract: the committed engine
pin replaces the retired paired-build/tag resolver. The producer binds the actual SDK manifest
and static-library hashes, source commit/tree, lock, Python SOABI, platform, run and workspace.
It refuses source drift before packing. Consumers read those facts independently, verify the
archive and every restored byte/mode, then prove the extension imports from that tree at the
checked-out commit. Restore never falls back to compiling or to another SDK/source.

The native job packs before executing its tests so diagnostic jobs can still inspect the same
artifact after a test failure. Core waits for that producer; existing native/core test selections
are retained. Core, CLI, notebook, docs, system, app bootstrap and browser-reference jobs reuse
the default native build. The app's own Qt host/core configuration and WebAssembly target remain
separate builds; their ABI/worker definitions differ. Compiler caches continue to cover those.

The CLI/wheel dependency verifier retains the first standalone implementation's exact system
allowlist; a system-root prefix or arbitrary API-set spelling is insufficient. The Windows
DLL profile additionally admits the named Universal CRT contracts in [Microsoft KB2999226](https://support.microsoft.com/en-us/servicing/os/windows/2020/04/update-for-universal-c-runtime-in-windows).
Unknown imports must be carried from the qualified SDK or refuse. The Crysta producer applies
the same named UCRT rule, rather than trusting an arbitrary api-ms-win vendor namespace.

Runtime licence collection shares the desktop's existing nearest-package ownership and
locked-archive recovery implementation. CLI/wheel runtime files must all resolve to an actual
locked package, including compiler C++/CRT libraries, and their full notices are included in
the archive/wheel. The installed-wheel checks preserve private Linux C++ symbols, reject a
dynamic libstdc++ dependency, preload the OS C++ runtime, and exercise both real PyZMQ import
orders before calculation. PyZMQ is a locked packaging-test dependency, not a shipped app library.


The pull-request browser compile also restores the shared wasm-cache action, including the
compiler cache. It uses the same toolchain/compiler cache policy as the full browser CI and
Pages build. Changes to that action, browser build scripts or their workflows require the
pull-request multithread build and assistant-exclusion check, even without an assistant source edit.


Object and browser-toolchain caches restore before building and save explicitly after the
attempt, including a later compile or qualification failure. The shared browser action exposes
restore/save operations, and each caller saves only after its restore/setup succeeded. Object
keys distinguish the job's snapshot. Windows SDK bootstrap uses Ninja so CMake's existing
compiler launcher also applies there; MSVC and the release DLL CRT stay unchanged. Qualified
SDK archives still enter their separate cache only after complete qualification and output
checks. A saved object cache never represents a successful test or a qualified SDK.


The SDK producer installs only Crysta's cpp-ci environment, which already includes the genuine
binding and test/numerics dependencies consumed by corpus policy. Installing the default binding
first duplicated that compilation before sdk-pack installed cpp-ci. The existing setup wrapper
therefore accepts an environment selection, defaulting to its previous default for other callers.
This changes bootstrap duplication, not SDK test inventory or corpus-policy admission.


The Windows binding bootstrap selects Ninja through the environment, so Crysta's cpp
activation clears inherited Visual Studio-only platform, toolset and instance defaults for that
selection. The existing explicit -G Ninja SDK/installer calls already override those environment
defaults. Both forms are exercised by real CMake controls. MSVC still selects x64, and SDK
compiler/CRT compatibility checks remain mandatory.


Both native CMake entries resolve an exact bare ccache launcher to an absolute executable
before Windows compiler probes. The activated prefix's Library/bin is an explicit lookup
hint, so a bootstrap child does not depend on ambient PATH finding that executable. Missing
ccache refuses when requested; explicit empty, custom and list launchers retain their meaning.
The rule covers enabled project languages (Crysta C++; Edi C and C++) and preserves Unix
lookup. This keeps the existing cache
owner across the binding bootstrap, SDK and app configurations without changing the backend.

The enabled language launcher variables also join CMake's try-compile platform variables.
Compiler probes run a nested CMake project, which must inherit the chosen resolved, empty,
custom or list value instead of re-importing the original environment default. Real native
compiler configure/probe controls cover this boundary; a successful post-configure Ninja
command alone does not qualify it.
The observer compares absolute launcher executables by filesystem identity, so Windows
filename casing cannot reject the same executable. Launcher arguments remain exact;
relative and explicitly empty selections still compare exactly. Failed nested execution
reports the actual working-directory and command records without weakening forwarding checks.


## Check locked ABI packages before cold compilation

Before installing or compiling an uncached SDK, the producer compares every required
ABI package's exact version and build in Crysta's cpp-ci lock with the installer lock.
All three platforms additionally compare Edi's default and app environments. The existing
SDK lock reader and required package inventory own this check. Missing or mismatched packages refuse before bootstrap.
A metadata-only Python setup supplies the reader's declared language version without
updating PATH or Python root hints. Only the check invokes its explicit executable;
Pixi's locked Python remains authoritative for subsequent CMake/binding builds.
The fixed matrix platform is assigned directly inside the check's script. A Windows
compiler environment already contains `Platform`, which collides case-insensitively
with a step environment entry named `PLATFORM`; Bash cannot rely on that uppercase
spelling surviving the runner's merge.

This admission check joins the producer recipe hash. Cache hits still require the
existing independent consumer manifest and binary qualification checks. Neither object
cache reuse nor matching package locks substitutes for executed SDK tests, staged runtime
qualification or source identity. The common doctest interface supplies complete standard
stream types to every test tier; the SDK's initial Ninja build collects independent
compile errors across all existing tiers and the report probe, then refuses on any failure.

Compiler-object restore prefers the exact engine lock and then the same platform's
prior objects. Ccache still checks compiler content and each full compilation input;
the broader object lookup does not admit a qualified SDK or relax package matching.
This preserves reusable objects when an unrelated lock record or compiler selector
package build changes. Complete SDK archive keys remain exact source and recipe.


Failed native SDK qualification retains its raw XML and stdout/stderr observations
in a separate platform/source-named diagnostic artifact after the packer removes
its scratch checkout. Diagnostic artifacts never use the qualified SDK artifact
name, never satisfy consumer transfer, and never populate the qualified archive
cache. The existing successful-output checks and publication gates remain required.


Source receipt append and archive-file extraction use the same Python tarfile helper
in the SDK producer, installer and core/source consumer. Windows drive prefixes must
remain local path operands; shell tar may interpret a drive colon as a remote host.
Git still creates the source archive from the exact pin, the receipt still binds its
Git objects, and extraction uses the SDK reader's data filter. The helper belongs to
the producer recipe identity, so a changed archive policy cannot reuse an older recipe.


## Three-platform Edi native qualification

The `native`, `core` and `cli-python` matrices include Linux x64, macOS arm64 and Windows
x64. Windows is a leg of the same jobs and tasks, not an installer-only substitute for Edi
qualification. Native production runs the same C++ unit/integration binaries and CLI/Python
stream parity check; core and CLI jobs restore the same-run platform artifact and execute the
same declared tests. All three legs use Bash; Windows uses Git for Windows Bash and the
qualified MSVC toolset. Unix shell packages remain target-specific in Pixi. Python's minor
and the Windows CRT/OpenMP package identities match the SDK/installer contract.

Windows checks the repository out with Git's own protection and without a list of excluded names: the lint
job refuses a tracked path that some platform reads otherwise (`tools/ci/portable_paths.py`), and the source
export holds crysta's paths to the same rule. The matrix and checkout gates compare all three hosts
and reject an omitted host or sibling SDK.
Windows executable suffixes and the qualified `.lib` SDK member are resolved explicitly.

Native artifact production validates both shipped CLI version forms: release builds print
`edi <version>` and ordinary builds print `easydiffraction (edi core <version>)`. Both require
a successful process and one complete version line, alongside the existing exact-source
extension and executable checks. This corrects the obsolete release-only expectation without
changing CLI output. Native compiler caches save after an attempted build even when a later
packaging/test check fails, following the existing app and SDK cache policy. SDK archive
cache identity and qualification remain unchanged by these consumer repairs.


The native CLI uses the existing `core/src/windows_sdk.hpp` import boundary for
Windows APIs, including its performance observer build. That wrapper already removes
GDI's `ERROR` macro before it can replace the public fit-status enum. CLI entry points
and transport code share that boundary; direct SDK imports cannot bypass it. The
Windows native compile and the importer census gate this existing portability rule.

The early ABI check now covers installer, root default and app locks on all three
platforms. The former Windows exception applied before the root manifest supported
Windows; it is removed with that support. The selected metadata interpreter runs
the same lock reader for every consumer. Changing this producer recipe invalidates
the qualified archive cache once; compiler object caches remain eligible for reuse.

Installer compiler objects follow the same explicit restore/save boundary as SDK
and native CI builds. A successful restore may save objects after a later build or
qualification failure; cancellation or a failed/skipped restore prevents saving.
The exact platform/toolchain cache key is retained. This does not promote failed
SDK archives, native artifacts or installers into qualified release inputs.

Native test probes must include SDK declarations with their original access specifiers.
MSVC encodes member access in decorated names; an access-keyword macro around an indirect
SDK include can therefore link on ELF while requesting different symbols on Windows.
The internal cache-index probe uses public accessors and needs no such macro. The retained
transaction probe preloads the SDK umbrella before its application-only access injection.
A source census exercises comments, raw strings, continued directives and conditional
preloads, and rejects the committed failing internal-probe preimage. The actual transposed
index exercise remains a required native executable; no SDK exports or package variant change.

Consumer compiler-cache families use the committed root manifest and lock bytes at HEAD.
The working lock may acquire editable-package metadata while Pixi realizes the app environment;
that cannot change the restore/save family within a job. Missing committed inputs refuse
before environment/output files are modified. This groups candidate compiler objects only:
ccache still hashes compiler content and full compilation inputs, and SDK/native artifact
admission retains its independent source, ABI, recipe and qualification checks. Actual helper
subprocess tests exercise local rewrites, real committed changes and missing Git/input proof
for all three runner labels. No SDK qualification recipe changes for this repair.

Reference readers distinguish a real Crysta checkout from the exported source supplied by the
SDK producer. A checkout must resolve its own Git identity; an export must carry a full
CRYSTA_SOURCE_SHA. Both must match the selected extension's linked prefix. Running Git in an
export can otherwise discover the enclosing Edi repository and falsely report its commit as
Crysta's. Missing/malformed export records and broken real checkouts refuse explicitly.

Within the repository's configured cache limit, the SDK producer retains qualified archives and
compiler objects, not a second complete Pixi builder-environment snapshot per platform. Consumer
environments retain the wrapper's cached default, and WASM retains its toolchain and object
layers. The shared wrapper forwards this explicit cache policy while preserving the pinned
launcher, frozen installation and job-scoped binary path. Changing the producer/setup recipe
invalidates archive qualification as usual; existing compiler objects remain reusable. No paid
storage limit is enabled and no qualified artifact is deleted by this policy.

The Python fit policy preserves the same scratch test/reference layout for an exported SDK
source as for a Git checkout. Exported tests/fitting keeps its sibling tests/fixtures rather
than being copied as an isolated corpus. Explicit standalone corpus overrides retain their
narrow copy behavior. Source fingerprinting, fit-site admission and session cleanup remain
mandatory. A registered FullProf fit can use an exact staged copy of its captured PCR and
its declared measured-data and instrument companions. The registry names the staged PCR filename
when the capture is stored under a different name. This permits testing the FullProf loader with
the measured data used by the reference and still requires the linked Crysta corpus to resolve.
Workflow observers also follow local reusable workflows to inspect real runners
and source-token scopes; missing, opaque, malformed or cyclic calls refuse instead of hiding
jobs. Source acquisition requires contents:read only, with fork-visible source checks token-free.

### Gate migration from the retired discovery protocol

The former Crysta PR/release discovery, history-pagination, paired-branch and
release-digest pin tests no longer exercise a supported path. Their replacement
executes the current local archive reader with independently authored SDK bytes
and ABI locks, verifies exact cold acquisition and warm revalidation, rejects
source/platform/library/ABI/qualification substitutions, and proves ambient branch
context cannot override the declared commit. Pin updates and read-only checks
remain explicit and publication-free. The retired REST simulator and its unused
paired-world fixture leave the active suite; their history remains in Git.
Existing native transport, source-receipt, Windows DLL/ABI and producer workflow
controls continue to prove the corresponding current boundaries. No compatibility
stub is added to production to satisfy the retired acquisition API.

The SDK producer prints its actual compiler-cache statistics around each pack
attempt, including a failed qualification. The original pack exit status still
refuses source archiving and artifact promotion. Crysta normalizes only its own
isolated scratch paths for compiler caching; every platform runs the same real
CMake hit/invalidation preflight before the normal C++ and corpus qualification.

Survey date-window controls run in the browser job immediately after the shared
Chrome toolchain is installed. They stage authored assets plus the actual generated
feedback settings and execute the survey, including its permanent General choice
and inclusive dated-event windows. Core's in-process test tier has no browser
prerequisite. Changes to these controls/assets, browser observers, source-receipt
helpers, the engine pin or package locks require browser qualification through the
same changed-input filter; explicit omission controls guard that declaration.


### Native test transport and allocation coverage

The Windows native producer builds the same Edi test targets as Linux and macOS.
Fixture lookup uses filesystem parents rather than splitting the compiler's path
on a Unix separator. Saved-file byte witnesses read and write in binary mode,
matching the existing core reader; the CRT must not silently transform their
reference bytes. The descent registry comparison retains exact bytes after the
explicit native stdout LF-to-platform-newline transport that Crysta's CLI uses.
Its schema, field ordering, registry contents and final newline remain checked;
LF and CRLF transports run the same positive and substitution controls.

Allocation-failure sweeps measure an unfaulted operation's actual allocation count
before injecting every point, then require the successful control and complete
failure coverage. The former fixed budget depended on the standard library's
allocation behavior and could exhaust before success on MSVC. Storage, lifetime,
source and ownership assertions remain identical at every injected failure.


The shared Pixi environment explicitly enables Python UTF-8 mode on every native
platform, independent of the runner's legacy locale. Catalogue JSON/YAML/project
text readers and writers also name UTF-8 at their file boundary. The real record
CLI is exercised under an uncoerced C locale with Unicode titles retained. This
extends the existing native consumer environment and catalogue paths; it adds no
Windows-specific test invocation or alternate data format.


The runtime-manifest audit fetches full Edi source history, matching the native
and core producers. Collection imports immutable published-source references
through Git object identities; a shallow checkout cannot prove those references.
The audit retains the same archived hashes and refuses missing objects rather
than replacing them with current product output.


Native regression readers account explicitly for the Windows text-mode newline
transport of EDI output. They map CRLF to LF only for that host's EDI comparison;
opaque files, values, comments, row order and every original hash remain checked.
Scratch project records are written with declared UTF-8/LF so fixture construction
does not introduce an unrelated native newline into the captured input. Receipt
source/header/recipe keys also use portable relative identifiers on every host;
absolute filesystem paths remain native while opening files.


The fitted saved-byte witness explicitly replays its original ladder and
chi-square-change conditions, as the browser's historical solver vehicle does.
It retains the original iteration count, all fitted values and uncertainties,
and every scientific hash. Later saved stop diagnostics must match the live
fit, with unique finite nonnegative values at serialization precision, before
only those fields and the explicit historical selectors leave the old-format
comparison. Ordinary saves and current-default solver qualification are unchanged.


The common core-test job setup also exposes the actual Bash selected by Actions
to Python children. It passes that running executable directly to one Python helper and
prepends its validated directory through GITHUB_PATH, without rediscovering a
shell by name. This prevents Windows' unrelated WSL launcher from intercepting
nested Bash commands. The same entry point and validation run on every host;
missing executables or multiline environment entries refuse before mutation. Git Bash can
report its running path without `.exe`; only an existing adjacent executable with that
suffix is accepted when the exact unsuffixed file is absent. It never falls back to PATH.


The same portable inventory-key contract covers retained CLI seed trees,
FullProf input hashes, Git-tracked notebook identities, SDK archive member names
and native-written browser capture names. Their file contents and hashes remain
unchanged. The ordinary native parser consumer resolves its platform executable
suffix before invocation; every original parser route and source-identity check
still runs on Windows.


CMake trace observers use CMake's forward-slash path spelling on every host,
including caller/return-marker identity. Native path spelling cannot make a real
entered module look unexecuted. The configure subprocess retains a finite
fifteen-second limit for host startup; original preservation, refusal and
control-flow assertions are unchanged.


Unreadable-regular-file tests share one Python context manager and prove a real
second read is denied before exercising the loader or saver. POSIX uses the
file's mode; Windows uses an exclusive existing-file handle because chmod does
not remove Windows read access. Both preserve the original file, test the same
I/O refusal and restore access in finally. A missing file refuses the vehicle;
no platform skips or substitute directory inputs stand in for unreadability.
Dangling-link identity comparisons resolve both path spellings before comparing.


Shell selection belongs to the consumer test job, after its environment setup;
it does not change the SDK producer's setup action or recipe. Qualified SDK
archive identity therefore stays intact when only test-shell routing changes.
The same setup runs for Linux, macOS and Windows in the existing core matrix.


Recorded assistant-trial comparisons use the same archived provenance insertion
check as browser references. The original complete scientific-reference hash remains
mandatory after removing only its verified provenance annotation in memory. Changed
values, tolerances or source metadata still refuse; retained trial outputs and findings
are not recaptured.
