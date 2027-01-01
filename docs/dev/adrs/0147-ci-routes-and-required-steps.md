# 0147. CI routes, their required jobs and steps, and every test's outcome

- **Status:** Accepted; its section "crysta is built and tested once per commit" superseded by [ADR-0148](0148-crysta-built-in-its-own-public-repository.md)
- **Date:** 2026-12-17
- **Implementation:** 🟡 In place. The candidate's time on GitHub's machines is not measured yet.
- **Priority:** High

This extends [ADR-0083](0083-edi-builds-crysta-in-its-own-ci.md), [ADR-0112](0112-crysta-checks-run-in-edi-ci.md), [ADR-0121](0121-ci-builds-once-then-balanced-shards.md) and [ADR-0128](0128-fast-dev-checks-and-full-ci.md).

## Context

A job or step of the release run could be renamed, removed or made conditional in a pull request that never
runs it. Nobody saw the loss until the next release run, or every later merge was refused because the merge
check still asked for the old name.

A job that reached its time limit also lost the results of all its tests, so one slow part hid hundreds of
outcomes, and a part that never ran left nothing that said so.

crysta was compiled and tested again in many runs of the same pinned commit: for each platform's archive, for the
browser, for ThreadSanitizer, and in the checks of every full run.

The nightly and the release run did the same work on every platform. The few macOS machines made both last six hours,
and two nightlies a day waited for each other.

## Decision

### What runs when

| Route | Started by | Contents |
| --- | --- | --- |
| fast | a pull request into `dev`, a push to `dev` | Linux build, lint and the selected tests (ADR-0128) |
| candidate | by hand on `dev` with `release=true` | Linux: every test, both CIF matrices included. Windows: build, C++, command line, app cases and the Python tests of the `windows-platform` group. macOS: build and only what tests macOS: the C++ tests, the crysta consumer, the surface checks and the app tests of the `macos-platform` group, in two parts. The browser build and its checks |
| nightly | 05:00 UTC on `dev` | the candidate without the CIF matrices |
| macOS full | Sunday after the nightly starts, and by hand with `macos_full=true` | every macOS test: core, C++, command line, assistant, all the app tests, the system tier and the CIF matrices, and no other platform. It runs outside the nightly's two hours, and its reds are routed like any other |

- The pull request from `dev` to `main` runs the content check alone, and a push to `main` runs no tests: `main` receives
  the tree the candidate tested.
- A release needs a macOS full run at the same commit, so it is started the evening before.
- `tools/ci/test-cohorts.json` names the cohorts that run on one platform only: lessons and the selector, on Linux.
  The build jobs list a cohort only on its platforms, and a release owes macOS every other test of the candidate's
  Linux list. The system tier and the CIF matrices run on macOS in the macOS full run (`system · macOS`,
  `CIF · macOS`). The CIF matrices have 20 parts on Linux and 36 on macOS, with timing estimates in
  `tools/ci/system-seconds.json` from
  [Linux](https://github.com/enhantica/edi/actions/runs/52215689324) and [macOS](https://github.com/enhantica/edi/actions/runs/52215706291).
  The report requires every CIF part when the platform's build lists CIF cases.
  Every CIF part reads only the timing estimates committed at the run's revision. New measurements are kept as
  artifacts, so re-running a part cannot move cases between parts that have already run.
  A test whose own skip mark rules macOS out counts only where it passed on another platform.
- Each handoff between jobs (test lists, outcomes, built wheels and sites, selector builds, crysta's qualification)
  counts only as kept by its producer job's latest execution, in its name's attempt or in that execution's time.
- The fast route builds Linux only; the macOS and Windows apps are built in the full routes. Its app build leaves QML
  to be compiled when it loads (`EDI_QML_CACHEGEN=OFF`), which saves the ahead-of-time compile. A full route compiles
  QML ahead of time, as the published app does, and only a full route keeps its app for reuse.
- A test runs on one platform unless it tests that platform. The macOS parts of the nightly and the candidate get the
  `platform` cadence (`tools/ci/ci_shard.py`, `platform_units` in `ci-shards.json`) and `EDI_CORE_GROUP` and
  `EDI_APP_GROUP` set to `macos-platform`; all of macOS fits two 30-minute parts that way, where the whole suite needed
  about 13 (decision of 2026-12-18).
- The regular macOS route leaves out the system tier and CIF matrices. The system files in the `macos-platform`
  group are app cases and run with the app's tests (owner, 2026-12-17).
- clang-tidy and cppcheck run on Linux only, in seven parts: the same code would be analysed again on each platform,
  and the code only one platform builds is compiled there with warnings as errors (owner, 2026-12-17). The browser keeps
  its startup syntax check.
- `tests/test-groups.json` names the `macos-platform` files: what can differ on a Mac, such as opening and saving,
  native dialogs, fonts and drawing. A run that asks for the group refuses when it names no file.
- `python3 tools/ci/ci_shard.py plan Linux night` lists Linux's night test parts. `night_shards` in `ci-shards.json`
  counts them, with the dedicated parts of `night_apart`: the walkthroughs, two parts of the lesson results, nine of
  ordinary assistant interface cases, four of the slow shown fits, five of the shown fit sequences and two of the
  project-load cases. The report requires each of these parts. The planner adds one part for each of the two cases in
  the `app-long` group in `tests/test-groups.json`, and `night_more` adds eight general parts. That makes 110
  parts: 100, 8 and 2. A case of `app-long` is planned at 1000 s: the two took 907 and 1000 s on 1 January 2027.
- The number follows from the measured times: no Linux night part is planned over 15 minutes of tests, apart from the
  `app-long` cases, and a general part has about 7. Of a part's 25 minutes before its tests stop, the set-up takes about
  10, measured on 1 January 2027, and 15 at most. That day 77 parts were planned to end after 21 minutes, and 13 of them
  were cut. When a full run ends with new times, they go into `app-durations.json`, and the counts are raised if the
  plan then breaks this rule. One more part costs about 10 minutes of a machine.
- The lint job refuses a test part of any platform that is planned to end, set-up included, less than 3 minutes before
  its tests stop (`tools/ci/ci_shape.py`). In the run of 1 January 2027 the parts ended at most 2.7 minutes later than
  their set-up and the times of their tests.
- `tools/ci/assistant_split.py` fills the assistant's night parts by the times in `assistant-seconds.json`: at most 15
  minutes of tests each, since the set-up takes up to 9. A long function is cut into its data rows. A part that
  reaches its time limit ends the program and records every case it did not reach as not run.
- The ThreadSanitizer check runs once in its own job, `two threads · Linux`. The pull request plan has six parts.
  The shared parts are assigned Python and Qt Quick files and other test steps by the measured times in ADR-0121. The
  Linux system tier has 44 parts. The onboarding capture and GUI watchdog traces are made once a run by
  `app inputs · Linux` and handed to the app test parts.
- A system part takes whole files, split by recorded times, also from red runs. The files that compile an app of their
  own (`builders` in `ci-shards.json`) run at night in `app builders · Linux`, since a build alone can take
  longer than a system part; those that share an app run in one part. The app is not handed on from the build
  job: its receipt and package hold some of the calculation library's source, which no stored file may (ADR-0083).
- The thread selector's checks (`selector` in `ci-shards.json`) run an instrumented copy of the app for each of the
  desktop and the browser. A full run makes each copy once: the Linux build job links the desktop one from its own
  build, compiling only the files the observers change, and `selector receipt · Linux · browser` builds the other.
  `selector receipt · Linux · desktop` compiles nothing: it checks the linked copy against its receipt.
  Each keeps its receipt, executable and served files, which hold no line of the library's source; `selector · Linux`
  fetches both and runs those files, which every other route leaves out, a pull request included (decision of 2026-12-19). The four
  integration files among them (the app build cache, its cache closure, the fixture host's isolation and the compiled
  app's environment) ran on the fast route before; they need the instrumented build, so they now run on the nightly
  and the candidate only, and a pull request that changes the app build learns of a break at the next nightly. The
  Linux build job lists them, so a full run whose selector job did not run is red, and both full routes require the
  two jobs.
- Every full run reads `tools/ci/known-reds.toml`, the candidate too. An entry expires after at most 30 days, and
  then only its own test turns red. Any red that is not listed stops the release.
- A `[[check]]` entry in the same list names a CI check that is not a test, under the same expiry and owner rules.
  Only `per-pr-audit` reads one: the full run's runtime audit then passes its tests without a recorded runtime and its
  recorded runtimes of tests that no longer exist, and only those two findings, until the entry expires. Every run's lint job refuses a test function that the change adds without a
  recorded runtime, reading the test files' source against the base, so the gap cannot grow while the entry stands.

### Required jobs and steps

`tools/ci/required-steps.json` lists, for each CI route, the jobs that must run, and for each job its required
steps and the conditions they run under.

- The `lint` job checks every pull request against the list **of its base branch**, with the base branch's copy
  of the check, and reads all workflows, also those the pull request does not run. Editing the list in the same
  pull request does not change the result.
- A missing or renamed job or step, a new condition, an ignored failure, and an incomplete set of parts are
  errors. Adding a job or step needs only its entry.
- Removing or renaming takes two pull requests. The first adds a dated `retired` row with the reason. The second
  makes the change. A new condition is first added as a second accepted text.
- Every workflow file is either on a route or listed in `other_workflows` with the reason it is not.

### Every test has an outcome

The build job of each platform lists the tests the run must report, from its own build and with the scripts that
run them. `Report` compares that list with what the parts recorded.

- Each test writes a line when it starts and one when it ends, with its outcome, time and failure text
  (`tools/ci/outcomes.py`). pytest, the C++ programs, the Qt Quick files, the lessons and the browser checks all
  write the same form. A part that is cut writes each planned test it did not reach as `not run`. `Report` counts
  these in a column of their own, lists them by name, and is red for them. A Qt function normally has the worst outcome of its data rows. A file with
  a declared data-row schedule lists, runs and records each scheduled tag by its full Qt selector.
- Tests stop 5 minutes before the job's limit, so the record is uploaded and the failures are in the log. A test
  that runs past 10 minutes (`EDI_TEST_MINUTES`) fails with the line it was on, and its part goes on with the next
  test. The rule is 30 minutes for a job. The Linux test parts keep to it; the macOS test parts have
  240 until a run passes. At 30 every part was cut inside the shared set-up of the project tests (2026-12-26), and at 90
  before the Qt Quick files ended (2026-12-28). The macOS full run has seven parts: four general test parts
  and one part each for the ordinary Assistant interface cases, the shown and sequence cases together, and
  the three project-load steps.
- The macOS report requires every planned test part, and a green result of five steps on the parts planned for them: the
  ordinary assistant interface cases, the shown and sequence cases, and the three project-load steps.
- On macOS the assistant's interface tests stop after 205 minutes. Their results stay in the step's log, which is filtered
  and is there after a cut too. The other macOS steps that take minutes and had no limit (the C++ tests, the CLI projects,
  the assistant's edits, the screenshot capture; at most 8 measured) have 30.
- The macOS system parts have 120 minutes; the one with most of the tutorial walks needs about 77. The macOS CIF parts have
  120 too: their test step may take 85, and the set-up and the uploads need the rest.
- The Linux system parts have 115 minutes for a time: 8 for the set-up, 85 for the tests, 15 for the seeded series of
  the first part and 5 at the end. At 90 that series was not run (2026-12-29). At 30, twelve of the 24 were cut
  (2026-12-26), so there were no times to split them by. The first full run whose parts all end gives those times;
  then the parts are split by them and the limit goes back to 30. The times of the night of 30 December 2026 allow
  44 parts; the limit goes back once a run has shown that they all end in time.
- A step that prepares an input for some tests does not hold back the others when it fails. It stays red, the tests run,
  and one that fails or would skip for want of that input fails as "not prepared" (`tools/ci/not_prepared.py`). On
  28 December 2026 one crashed screenshot capture had left out a part's whole app group.
- The slow seeded series of the first system part runs after the part's results are uploaded, and only when the job has
  15 minutes left for it. Otherwise its step is red as "not run".
- The browser checks run in three parts on a full route, side by side: the app's own checks, the fits on both routes,
  and the one-worker fits with the timing. In one part they were cut at 40 minutes (2026-12-27). A part has 60 minutes:
  up to 7 of set-up and at most 50 for its steps, which is 50 for the fits, and 30 and 20 in the last part. Measured
  on 2026-12-27: the app's checks took 23 minutes, the one-worker fits 14, the timing 2, and the four routes of the
  fits 29 together: LBCO 6.8 and 6.8, NCAF 7.5 and 7.7. In the run before, the first NCAF route was cut at 8 and the
  second never started.
- A browser step has the same condition in every part. In a part that does not have the check it ends at once, and a
  check that no part has fails in every part. `report · WebAssembly` reads the steps only; the run's last job, `Report`,
  also fails when a listed browser check has no outcome. crysta's thread and SIMD observers run with crysta's own checks.
- The app builders have 120 minutes and the selector's browser app 150, on the same terms. Both build an app for the
  browser with two compilers; with four, three machines were shut down in one run (2026-12-26).
- The one lasting exception to the 30 minutes is the
  nightly's and the release run's `static · Linux · apart`, the analyzer on a file too large to analyse in 30 minutes (ADR-0093, decision 10).
- The Linux system parts get what the lesson and site gates read from the full runs' own jobs: `wheel · Linux` builds
  the wheel as the release does, with the qualified SDK, and the wheels its offline lesson run installs
  (`EDI_TUTORIAL_WHEEL`, `EDI_TUTORIAL_WHEELHOUSE`); `docs` keeps the built site (`EDI_DOCS_SITE`). A part whose
  input job failed runs without that input, so those gates fail by name.
- A job with the step "Keep every test's outcome" that kept no record is a red of `Report` under its own name,
  whatever its own result. A part planned to run only whole projects or documents, or any part of a pull request
  without core tests, writes an empty record instead. The list of a route without tests says so in one line.
  The verification notebooks are listed and recorded like the other tests.
- A listed test with no outcome, an unfinished one, and one that ran unlisted fail `Report`. The newest attempt of
  a part counts.
- A skipped test must pass on another platform at the same commit. One that passed on that platform in the last
  accepted run may not skip there. There is no list of allowed skips.
- Every test file and native test program has a CI job, or stands in `tests/tests-without-a-job.toml` with its reason
  and a last day (`tools/checks/tests_have_a_job.py`, part of lint). Until January 2027 the Qt Quick files in
  `tests/fixtures/app_cases` ran in no job. They run with the Qt Quick tier now, and a pull request that builds the app
  runs those on save, load, fit, undo and export (`app-user-data` in `tests/test-groups.json`). The nightly also runs
  the small native test programs (`tools/ci/app-test-programs.sh`).
- The Qt Quick tier starts one process per file or scheduled piece. A file with individually scheduled
  data rows or a per-function time limit starts one process per scheduled selector. The shard plan
  spreads files with an explicit minimum piece count across parts before assigning a second piece of
  that file to any part. The tier applies the configured Qt function timeout outside each independently
  scheduled process, so a stalled process ends in time for the rest of its part to run.

### Builds stay warm

GitHub keeps 10 GB of caches for the whole repository and drops the least recently used. Each push to a pull request
saved its own 0.5 GB Linux cache, which pushed out the macOS and Windows caches that only the night builds renew.

- Only a run on `dev` or a `next-*` branch saves a cache of edi's own build, and a short job at its end deletes the one
  it replaces (`tools/ci/prune_caches.py`). A pull request reads the caches of `dev`. The job keeps the newest cache of
  each kind for each branch and pull request, and none of a closed pull request or a deleted branch. The caches stay
  under 9 GB: above that the pull requests' caches go first, then those of other branches and of `next-*`, oldest
  first, so `dev` keeps its own.
- A release's builds on `main` save their caches too: `main` is the default branch, so it reads no cache of `dev`, and
  a build stopped at its limit can then be run again from what it compiled. The web build saves its compiler cache
  (0.14 GB) and the browser toolchain (0.7 GB), the installers their compiler caches (0.33 GB for Windows, 0.12 GB for
  macOS and 0.1 GB for Linux). Every branch can read `main`'s toolchain, and a build that finds it keeps no copy of its
  own. The short job deletes none of `main`'s caches; GitHub drops one that no run has read for seven days.
- A pull request that builds crysta saves two compiler caches: the Linux SDK's (0.1 GB) and the Python tests' (0.2 GB).
  Its next push needs them: 77 later pushes from 21 to 24 December 2026 changed the input of 5 % of the SDK's 322
  objects (the median), where a build from `dev`'s newest crysta commit had to compile 88 %. A header most files
  include changes nearly every time crysta's `dev` moves. A run that a newer push stops saves what it compiled,
  and so does a desktop build of `dev` that fails or reaches its limit.
  The crysta pin run ends with a job that deletes the pull request's own older copies, so between two `dev` runs a
  pull request holds one copy of each, and two while a run is saving.
- crysta's caches leave out what a complete build did not use. Each `dev` merge had added 0.2 GB of objects that no
  later build read: the Windows SDK's cache went from 0.4 to 0.6 and 0.9 GB in two merges on 24 December 2026.
  Used means read or written since the job listed crysta's source, before it restored the cache. A cache left with
  less than a tenth of its results is named in the log and not saved: until 28 December 2026 the time came from the
  runner's event file, which it writes again before every step, so `dev` saved caches without a single result.
  The keys changed then (`ccache3-`), so that no run restores one of those. Only compiled results count, not manifests.
- The budget, at each cache's size limit: `dev` holds the Linux and macOS app caches (1 GB each), the Windows app cache
  (0.4 GB), the three native caches (0.4 GB each), the browser compiler cache (2 GB), the browser toolchain and
  crysta's own caches (about 0.4 GB on 2026-12-18): 6.0 GB, and the browser toolchain, not measured yet. `main`'s Pixi
  cache takes 0.75 GB. That leaves under 3.25 GB, so one `next-*` branch at a time fits with its native, app and browser
  caches as they are filled (0.7 GB for the six native and app caches on 2026-12-18), and a second one pushes the oldest
  out. A `next-*` branch saves its browser caches too: its crysta pin differs from `dev`'s, so it cannot use theirs. On 2026-12-18 eleven superseded pull-request caches held 5.1 GB of 10.4 GB,
  and GitHub dropped a `next-*` branch's caches between its cold and its warm run.
- A run of another branch can read only its own caches and those of `main`. A `next-*` branch keeps its own, so its
  second run builds warm and measures the build time `dev` will see; any other branch builds cold.
- The build job of each desktop platform also hands on the moc sources the static parts read. It has most of them
  already, and the separate moc jobs took 35 to 53 minutes.

### crysta is built and tested once per commit

`.github/workflows/crysta-pin.yml` is the only workflow that compiles or tests crysta. It runs for a pull request
and for a push to `dev`, and by hand for any crysta commit.

- It builds the pinned commit for Linux, macOS, Windows, the browser and ThreadSanitizer, and runs crysta's whole
  suite. A pull request into `dev` builds and tests Linux, the browser and ThreadSanitizer; every other run takes all
  platforms.
- A commit that passed is not run again. Its qualification is stored for 90 days, and a later run names the run
  that made it. The commit is built and tested again when an archive is gone or the way it is built changed, so the
  results always belong to the archives edi uses. One run a week repeats the whole set.
- A commit that failed is not run again either when a repeat cannot pass: every job ended, only Python parts failed,
  each part stored its record, and a part that ran all its tests failed. A later run for the same platforms then fails
  at once and names that run and its failed jobs. It never passes. The commit is tested again when the earlier run was
  cancelled or lost a job or a record, when no failed part ran to its end, when the files edi brings to these parts
  changed (`SIDE` in `tools/ci/crysta_pin.py`, the list of known failures among them), after three days, or by hand
  with `again`. Running the failed job of the named run again also helps: if it passes, that run qualifies the commit.
- Every other workflow takes the archives (`.github/workflows/crysta-archives.yml`) and waits while they are being
  made. `tools/ci/ci_shape.py` refuses a workflow that starts a crysta build or test elsewhere.
- A commit is qualified only when every collected test has an outcome (`tools/ci/qualification.py` in crysta).
- Some crysta tests need a processor with AVX-512, which hosted machines have only sometimes. They carry the mark
  `avx512` and may skip elsewhere. A separate job tries up to six machines for one that has it. If none has, the
  qualification says that these tests are not covered.

## Consequences

A renamed job fails in the pull request that renames it, and nowhere else. A wanted change to a required step
costs one small extra pull request.

A pull request that does not move the pin spends no time on crysta. A changed recipe or an expired archive costs one
full crysta run.

## Alternatives considered

- **Run everything on every platform in the candidate:** macOS alone takes about five hours on five machines.
- **Save edi's own caches per pull request too:** at 0.5 GB a push a few open ones already fill the space.
- **Compare with the list in the same pull request:** the job and its entry can disappear together.
- **Test crysta again in every full run:** the same commit gave the same answers for hours of machine time.
- **Reserve a machine with AVX-512:** hosted machines cannot be chosen by processor.
- **Keep the list where merges are checked:** it fell behind the workflows twice in one day and stopped all merges.
