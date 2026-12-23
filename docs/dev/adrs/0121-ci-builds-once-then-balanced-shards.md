# 0121. CI builds once per platform, then runs balanced test shards

- **Status:** Accepted
- **Date:** 2026-12-02
- **Implementation:** Platform builds, artifact consumers, static shards and reports are declared in the workflow.
  Hosted critical-path qualification is pending.
- **Priority:** High

## Context

One job per platform made every check of a platform wait for the one before it. crysta's Linux checks took about
85 minutes in one job against 37 in parallel jobs, and edi's `Linux` job ran past 1 h 40 min, most of it a serial
clang-tidy at its end. Parallel parts split by file, as before, each installed and built everything again and took
unequal time, since a few files hold most of the run time.

## Decision

1. **The same shape on every platform**, in `ci.yml` and in the public crysta repository's tests (ADR-0148): one build job (edi and crysta built once and
   kept as an artifact), then test shards that take that build, the static checks (clang-tidy, cppcheck, the runtime
   audit) beside the shards, then one report that names every failure of every shard (`Report`, ADR-0112's jobs
   included).
2. **Shards are balanced by committed test times**, never by file count: the longest tests first, each to the shard
   with the least time so far, a test without a time counted as the mean. crysta's shards read its
   `tests/per-pr-runtimes.tsv`.
3. **The shard count comes from one committed table**, `tools/ci/ci-shards.json` (Linux 6,
   Windows 2, macOS 4, WebAssembly 1). Static analysis runs on Linux alone (ADR-0147).
4. **Acceptance:** each platform's critical path, its build plus its slowest shard, is at most what it was before,
   measured on CI. The system tier stays nightly and release-only, in its own jobs.

## How edi's jobs follow it

- `native · <platform>` builds and stores the native code as `edi-native-<sdk>` on each desktop platform,
  beside `build · <platform>`, which builds the app tree and then restores that archive for the steps that load the
  native module or list its tests. The two trees compile their own copies of the core, so a cold build takes the
  longer of the two instead of their sum (measured 2026-12-17 to 18, cold: native 18, 35 and 38 min, app 29, 53 and 42
  min on Linux, macOS and Windows). Each keeps its own compiler cache. WebAssembly's build job builds both. Desktop
  app builds produce the test executables and the prerequisites those executables read. The store action checks
  the artifact for protected source before allowing an upload.
- When a build of the exact checkout already exists, the producer looks it up through the repository's
  Tests workflow across refs. A successful producer can supply its artifact while its test shards
  run. A retry can use an earlier attempt of its own run. It verifies the producer's run and attempt,
  checkout, SDK, locked packages and executable bytes before using it. A missing or incompatible
  artifact takes the fresh build route. The current producer binds the resulting artifact to its own
  attempt for its shards.
  The Linux and macOS producers run QML lint with their generated modules. Reuse requires that lint
  passed on the earlier producer. The test shards receive the GUI-base fonts used by the glyph check.
- A new dev head first produces its own app artifacts. Once its three desktop build jobs have
  passed, dispatch `ci.yml` on dev with `replay_app_from=RUN/ATTEMPT` from that push while dev
  still names the same commit. The separate replay restores and verifies each producer's app and SDK
  on its platform. The replay has no build fallback and runs no other CI jobs.
  Set `qualify_app_cases=true` with that producer input to run just the reviewed Linux App
  qualification. It can start after the producer's Linux build succeeds. The qualification restores
  the App, native artifact and SDK from the designated producer at the held dev head, then runs the
  cases selected by `tools.ci.app_case_qualification` with ordinary pytest verdicts. The log names
  each selected case after all three pass.
- `test · <platform> · k/N` restores the native and eligible app artifacts. The app test targets,
  standalone onboarding probes, qualified assistant runtimes and Linux desktop staging come from the
  producer. The assistant looks for the runtimes at the content-addressed paths compiled into the app
  executables. The transfer retains those paths and requires the runtime receipts and executable modes.
  The stale-toolchain recovery witness still configures and builds the host in the producer when its
  build driver changed.
- The Linux and macOS system shards restore the same verified app artifact as the ordinary test
  shards, from their platform's producer attempt. Its seven-day retention covers time spent waiting
  for a runner. The artifact includes the app, test runner, assistant runtimes and the tutorial
  transaction observer when built. Compiler and timing caches remain independent of this handoff.
  The jobs that read the artifact start once it is kept, also when a later or optional step of the build fails, and
  the static parts likewise once the generated moc files are kept. The build job stays red.
- The app's Python group runs in the app environment for its Qt and headless display tools. It
  imports the default environment's core build. CI uses the builds retained by the producer.
  On pushes, nightlies and release dispatches, the shared Linux and macOS parts each run a
  disjoint slice of the Python and Qt Quick groups. Short Python files share their module
  fixtures in collection order. Each part keeps collection order within a long file. Linux
  night cadence splits long files by case times and uses logged setup, call and teardown times
  where they exceed the earlier timing bank. These updates affect only the split. The platform report checks
  every shared Python slice named by the planner. The image comparison runs once per platform.
  ADR-0147 says which route runs the app checks on macOS.
  [Run 52139206374 timing source](https://github.com/enhantica/edi/actions/runs/52139206374)
- Shared desktop parts run disjoint pytest-split slices of the core suite.
  `tools/ci/core_durations.py` projects measured Python seconds from the committed
  `tests/per-pr-runtimes.tsv` through the same selectors the shard passes to pytest. It spreads
  module setup over that module's measured nodes. `tools/ci/ci_shard.py` balances the remaining
  steps using the platform timings in `tools/ci/ci-shards.json`. On a pull request, Linux runs
  the CLI projects and lessons in a dedicated part. On night cadence, the walkthrough plans,
  the built-in lesson results and the assistant UI cases have separate parts without core or app slices, so the
  shared parts can complete their work within the job budget. The assistant UI cases take about 160 minutes and have
  three parts of about 52 to 56 minutes: ordinary cases, slow shown fits, and shown Auto fit sequences. A night part may
  therefore run 80 minutes, though the tests of the other parts still stop before 30; a pull request's keeps 30
  (2026-12-28). The
  two-thread check runs in its own job (ADR-0147). The local walkthrough
  replay took 278.11 seconds. The built-in lessons took 996.12 seconds, including their existing
  failures and timeout paths, so the planner rounds that workload to 1,000 seconds.
- `static · <platform> · k/N` starts after its platform's build on a desktop platform, and takes the native
  artifact and the moc sources that build made. The parts verify the generated sources against their app configuration
  before analyzing them (ADR-0093). Windows uses the MSVC packaging configuration.
  Its first report compares with the current producer's full inventory because there was no earlier
  unsplit Windows run to preserve. The WebAssembly part checks browser startup JavaScript and the
  build and packaging shell scripts straight from the checkout. The WebAssembly build still treats
  C++ warnings as errors under Emscripten.
- `build · WebAssembly` publishes the site and packages the same ZIP, browser CLI and crysta pin for
  its test shards. Each `test · WebAssembly` part verifies that package and takes the Linux native artifact
  midway through the Linux build. The browser checks run against those inputs, in one part on a pull request and in
  three on a full route (ADR-0147).
- `report · <platform>` checks the inventory and reports the job and step verdicts for the platform.
  `Report` summarizes the whole run. The platform comparison uses hosted job start and end times
  from a qualifying run at this graph.

Give every job that runs on a runner a timeout. For a job with comparable durations on three
successful dev or main runs, use about twice the median, rounded up to a minute. Allow enough
room for a known slower success and for runner setup. Keep existing limits where a comparable
sample is missing. For a new limit with sparse history, use the successful samples available
or use the job's workload until the next successful runs provide timings.
The macOS static and system limits stay below the hosted runner ceiling. The macOS system
step expires first to leave time to upload diagnostics.
The WebAssembly parallel-engine step has a fixed 20-minute limit.

The static shards provide the regular analysis result. Task pull requests use the changed-file selection in ADR-0093.
CI on `dev`, nightly CI and release CI use the full static inventory.

In an integration run, the separate crysta checks run when the pin or another declared crysta input changes.
On a `dev` push, `changes` compares the push's `before` commit with its head. If the comparison is missing or
inconclusive, the checks run. edi jobs can use the SDK either way. Nightly and release CI use the full matrix.
Open a pin pull request only for a pin that differs from `dev`'s current pin.

The CI pruner cancels superseded runs and runs that are still stuck after their time limit.

## Consequences

More, shorter jobs: a red names its shard, and the report lists all of them at once. A shard that grows past the
others shows in the times and is fixed by the table or the times, not by moving tests by hand. A test run on its
own in a shard must not depend on another test having run first.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| One serial job per platform | Rejected by the owner: about 1.5–2 h instead of 37 min. |
| Parts split by file | Rejected: one crysta file holds about a third of the time, so the parts stayed unequal. |
| Times recorded on main as an artifact | Rejected for the split: a committed file reviews like code and needs no earlier run. |

## macOS capacity

On pushes to dev, the Linux `changes` job compares the committed input objects in
`tools/ci/macos-ci.json` with those of completed dev attempts. Each of the build, App
test and static groups can reuse its own previous pass. Its marker names that run,
attempt and head. App or static work that needs the native artifact still triggers the
native build. Crysta's macOS platform checks run when the Crysta inputs change. Its full
macOS suite, native checks and Python shards, does not run on pull requests or pushes, where
its long jobs would hold back edi's own macOS build and tests; the daily dispatch on dev
runs it. The macOS sanitizers run at night and in every full run.

On main, the nightly and Sunday schedules each compare with their own latest green
run's tree. They defer while dev Tests is queued or running. The schedule check runs
on Linux before any macOS jobs start.

Every job runs on a GitHub-hosted machine named in its workflow. `tools/ci/ci_shape.py` refuses
any other label, a runner group and a repository variable that chooses the machine.

A job's time limit is at most 1.5 times its longest successful run, rounded up to a whole minute, so
a stuck job ends soon and frees its machine. The cap is never below five minutes, because starting a
runner and restoring a cache take minutes whatever the job. `tools/ci/job-durations.json` holds
those times with the runs they come from, and `tools/ci/ci_shape.py` refuses a longer limit or a job
without an entry. Jobs that wait for another run or run an installer with time limits of its own,
and jobs that have not passed yet, have their limit and its reason in the same file and beside the
limit in the workflow. A job that passes for the first time gets the measured cap.

## Crysta Linux Python preparation

The full Linux Python matrix waits for one compiler-cache producer. On a miss
it runs the suite's existing dependency graph once, including the native test
binaries and web observers needed by the nightly group. The lock, commit,
runner family, preparation recipe and suite scope identify the checked cache.
A new commit starts from the newest cache of an earlier one with the same lock and recipe, and
rebuilds only what changed.
On an exact hit the producer installs only the locked cache tooling and hands on
the existing objects. A run-local artifact supplies every shard before Pixi
installs the editable module, including in diagnostic runs that save no cache.

The 24 release and nightly shards retain the existing runtime-balanced Python
selection and coverage command. Each shard has 24 minutes for its suite step
and 30 minutes including setup. The cold producer has a separate limit and an
unchanged pin can reuse a previous cache in GitHub's available cache scope.
