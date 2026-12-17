# 0112. crysta's checks run in edi's CI

- **Status:** Accepted
- **Date:** 2026-11-29
- **Implementation:** 🟡 The jobs run on every round; crysta's own workflows are retired when this work merges
- **Priority:** High
- **Amended by:** [ADR-0145](0145-ci-routes-and-required-steps.md). The checks run once per crysta commit, in
  `crysta-pin.yml`. Item 2 below is replaced, and `crysta-diagnostic.yml`, `crysta_final_round.py` and
  `crysta-inputs.txt` are gone.
- **Forward constraint (binding on new features):** a crysta check is added to `.github/workflows/crysta.yml`, never to
  a workflow in crysta, and a crysta commit counts as tested only through an edi run that pins it.

## Context

edi already builds and tests crysta's SDK at the pinned commit ([ADR-0083](0083-edi-builds-crysta-in-its-own-ci.md)).
crysta also ran its own CI on the same self-hosted machines, so every crysta change built crysta twice and waited for
two queues, and a crysta change could pass its own CI and still break edi. The owner decided to run crysta's checks in
edi's CI and to retire crysta's workflows.

## Decision

1. **One reusable workflow.** `.github/workflows/crysta.yml` takes a crysta commit and a set of rows and runs crysta's
   own checks on it: static checks and builds (`checks`, `tidy`, `cppcheck`, `release`), the sanitizers, the Python
   tiers (`python`, `python full`), the C++ and macOS full suites, `edi verification`, `performance`, `coverage`
   and `wheels`; the runtime audit is a step of `checks · Linux`. Its jobs appear in edi's runs as
   `crysta / <check> · <platform>`. On the pull-request route clang-tidy and the Python tiers run whole, one job
   each on Linux, since in parts each runner spent most of its time installing and building (amended 2026-12-02). `ci.yml` calls it with the
   pinned commit, and `crysta-diagnostic.yml` lets a person run it by hand on any crysta commit, saving no cache.
2. **Which rows run.** A pull request runs the round rows. They run in full only when a path in
   `tools/ci/crysta-inputs.txt` changed (`tools/ci/crysta_inputs.py`); otherwise each job runs only its marker step.
   The round before crysta merges (`tools/ci/crysta_final_round.py`), a push to main that moved the pin and the
   nightly run take the full set, without the full macOS suite on pull requests and pushes (ADR-0121).
3. **Full-suite shards.** Linux and macOS use the runtime-balanced pytest selector in
   `tools/ci/crysta_pytest.py` for the two groups defined by Crysta. Only the nightly group prepares the
   web observers. Linux keeps its Ubuntu 22.04 runner for the Python suite's byte comparisons and
   includes the nightly group at night and on release runs. macOS includes both groups wherever its full
   suite runs. The C++ suite, scalar and LTO checks, and seeded series have separate matrix entries
   where each already ran. Windows qualifies the native SDK in the SDK producer.

   The counts in `tools/ci/ci-shards.json` target about 30 minutes per Python shard. The Jobs API for
   dev runs `47330299287` and `47357324809` recorded 118–146 minutes in the macOS Python step alone
   and 19–37 minutes in each non-nightly Linux Python step. Nightly run `46994235748` recorded
   116–151 minutes per Linux nightly Python step. These steps include prerequisites, so dividing
   their total times across the new shards estimates the effect of fanning out the test work.
   Repeated setup, individual slow tests and runner queues still need to be measured on the new matrix.
4. **Nothing hidden by one red.** `tools/ci/crysta_tasks.py` runs each dependency of a crysta task on its own and then
   the task's tests, so a failing step does not hide the ones after it.
5. **Public logs.** Each job fetches crysta itself and prints only what each check found, by file, line and check,
   under the rules of ADR-0083 (`tools/ci/public_log.py`, `tools/ci/crysta_findings.py`).
6. **What proves a crysta commit.** Each job prints one subject line naming the crysta commit, its tree, the edi head,
   the pull request and its own run and attempt (`tools/ci/crysta_subject.py`). A crysta change is proven by the edi
   pull request that pins it (`pixi run crysta-sdk-pin <sha>`). Before crysta merges it tags that commit
   `build-<sha>`, so the pin still resolves after the squash; edi then merges on its own run.
7. **One exception, by need.** The ISODISTORT reference runs in its own scheduled workflow,
   `.github/workflows/isodistort.yml`, because it alone needs a write permission (the day's request counter is a git
   reference) and a live budget; it is not a row of `crysta.yml`, and no pull request, push or manual run reaches it.

## Consequences

- One queue and one build per crysta commit, and every crysta change is tested against edi.
- crysta keeps no CI of its own: its workflows, its pixi setup action and its SDK publishing go when this work merges.
  Its existing `build-*` tags and releases stay, since older edi revisions pin them.
- An edi pull request that changes nothing crysta reads still lists crysta's jobs, each ending at its marker step.
- crysta's and edi's caches share one Actions cache budget.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep crysta's own CI and also build crysta in edi | Rejected: every crysta change builds twice, and a green crysta run says nothing about edi. |
| Split the full Python tier by folder | Rejected: integration files of the nightly group read the web builds, which only the nightly parts make; split by crysta's own groups instead. |
| Trigger crysta's CI from edi's | Rejected: two runs in two repositories to tie together for one proof. |
