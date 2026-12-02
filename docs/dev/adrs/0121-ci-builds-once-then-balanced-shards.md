# 0121. CI builds once per platform, then runs balanced test shards

- **Status:** Accepted
- **Date:** 2026-12-02
- **Implementation:** 🟡 Partially implemented — the shard table and crysta's Linux Python shards are in; the edi platforms follow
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
   Windows 3, macOS 2, WebAssembly 1 until measured), sized to the runners each platform has.
4. **Acceptance:** each platform's critical path, its build plus its slowest shard, is at most what it was before,
   measured on CI. The system tier stays nightly and release-only, in its own jobs.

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
