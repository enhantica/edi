# 0121. CI builds once per platform, then runs balanced test shards

- **Status:** Accepted
- **Date:** 2026-12-02
- **Implementation:** 🟡 Partially implemented — crysta's Linux Python shards, edi's Linux, macOS, Windows and WebAssembly jobs and the same-shape check (`tools/ci/ci_shape.py`, run by `pixi run lint`) are in; `tools/ci/test-durations.json` is filled from the first run whose core tests pass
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

- `build · <platform>` builds the native code (kept as `edi-native-<sdk>`) and the app, saves the compiler cache,
  keeps the app for the system jobs and lists the files the static checks must take.
- `test · <platform> · k/N` restores that native build. Every shard runs its slice of the core tests (pytest-split
  over the committed `tools/ci/test-durations.json`, `EDI_TEST_SHARD`), and `tools/ci/ci_shard.py` gives it its
  share of the other test steps, from the step times in `tools/ci/ci-shards.json`. A shard that runs an app step
  builds the app from the build job's compiler cache, since those steps build their own test targets in `build/app`.
- `static · <platform> · k/N` (Linux and macOS, which the table lists under `static`) configures the app's tree from
  the native build, runs moc, then its part of clang-tidy and cppcheck on all the runner's cores. It starts with the
  build job, not after it, and waits only for the native build that job hands on midway: clang-tidy is the platform's
  longest path (one file, `app/src/app_info.cpp`, takes about 30 minutes on Linux).
- `report · <platform>` checks that the static parts processed every unit of the build's list
  (`tools/ci/static_join.py`) and lists every red job and step of the platform (`tools/ci/run_report.py --platform`).

- `app · WebAssembly` stays one job, its one shard: of its 33 minutes, building the site takes 18 and the browser
  checks 9, so a separate check job would add its own set-up and gain nothing. It does not wait for `build · Linux`:
  it builds the site first, then takes the native build that job hands on midway, which its checks import.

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
