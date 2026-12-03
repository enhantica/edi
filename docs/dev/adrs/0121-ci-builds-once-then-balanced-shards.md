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

1. **The same shape on every platform**, in `ci.yml` and `crysta.yml`: one build job (edi and crysta built once and
   kept as an artifact), then test shards that take that build, the static checks (clang-tidy, cppcheck, the runtime
   audit) beside the shards, then one report that names every failure of every shard (`Report`, ADR-0112's jobs
   included).
2. **Shards are balanced by committed test times**, never by file count: the longest tests first, each to the shard
   with the least time so far, a test without a time counted as the mean. crysta's shards read its
   `tests/per-pr-runtimes.tsv` (`tools/ci/crysta_pytest.py`).
3. **Only the shard count differs per platform**, from one committed table, `tools/ci/ci-shards.json` (Linux 4,
   Windows 3, macOS 2, WebAssembly 1), sized to the runners each platform has.
4. **Acceptance:** each platform's critical path, its build plus its slowest shard, is at most what it was before,
   measured on CI. The system tier stays nightly and release-only, in its own jobs.

## How edi's jobs follow it

- `build · <platform>` builds and stores the native code as `edi-native-<sdk>`. Desktop app builds
  produce the test executables and the prerequisites those executables read. The store action checks
  the artifact for protected source before allowing an upload.
- When a build of the exact checkout already exists, the producer looks it up through the repository's
  Tests workflow across refs. It verifies the previous producer's run and attempt, checkout, SDK,
  locked packages and executable bytes before using it. A missing or incompatible artifact takes the
  fresh build route. The current producer binds the resulting artifact to its own attempt for its shards.
  The Linux and macOS producers run QML lint with their generated modules. Reuse requires that lint
  passed on the earlier producer. The test shards receive the GUI-base fonts used by the glyph check.
- `test · <platform> · k/N` restores the native and eligible app artifacts. The app test targets,
  standalone onboarding probes, qualified assistant runtimes and Linux desktop staging come from the
  producer. The assistant looks for the runtimes at the content-addressed paths compiled into the app
  executables. The transfer retains those paths and requires the runtime receipts and executable modes.
  The stale-toolchain recovery witness still configures and builds the host in the producer when its
  build driver changed.
- The Linux and macOS system shards cache the app, test runner and assistant runtimes from the same
  producer attempt. They check the runtime receipts and executable modes before the system tests.
- The app's Python group runs in the app environment for its Qt and headless display tools. It
  imports the default environment's core build. CI uses the builds retained by the producer.
- Every desktop shard runs its pytest-split slice of the core suite. `tools/ci/core_durations.py`
  projects measured Python seconds from the committed `tests/per-pr-runtimes.tsv` through the same
  selectors the shard passes to pytest. It spreads module setup over that module's measured nodes.
  `tools/ci/ci_shard.py` balances the remaining steps using the platform timings in `tools/ci/ci-shards.json`.
- `static · <platform> · k/N` starts beside the build. Desktop parts wait for the native artifact
  midway, configure the app and run moc for the analyzers. Windows uses the MSVC packaging configuration.
  Its first report compares with the current producer's full inventory because there was no earlier
  unsplit Windows run to preserve. The WebAssembly part checks browser startup JavaScript and the
  build and packaging shell scripts straight from the checkout. The WebAssembly build still treats
  C++ warnings as errors under Emscripten.
- `build · WebAssembly` publishes the site and packages the same ZIP, browser CLI and crysta pin for
  its test shard. `test · WebAssembly · 1/1` verifies that package and takes the Linux native artifact
  midway through the Linux build. The browser checks run against those inputs.
- `report · <platform>` checks the inventory and reports the job and step verdicts for the platform.
  `Report` summarizes the whole run. The platform comparison uses hosted job start and end times
  from a qualifying run at this graph.

The test and static shards have explicit runner limits. In GitHub's job timing records, the
slowest Linux test in run `46933584266` took about 85 minutes, the slowest Linux static shard in
`47047204808` took 69 minutes, and the slowest macOS static shard in `46933584266` took about 139
minutes. Their limits are 105, 120 and 180 minutes. macOS tests have 120 minutes, and Windows
tests have 90 minutes, which leaves time for setup and the 60-minute Windows app-case step.
Windows static and WebAssembly tests have 150 minutes pending full-run measurements. WebAssembly
source-only static checks have 10 minutes. System jobs have 240 minutes because the last macOS
shard in the interrupted run `46619631684` had already run for 179 minutes when cancelled.

On a dev push, `changes` compares crysta's declared inputs at the push's `before` commit and head.
When all match, the separate crysta tests stay out and its SDK remains available to edi jobs.
Missing or unprovable comparison data leaves the crysta tests enabled. The nightly dev dispatch
still runs the full matrix.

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
