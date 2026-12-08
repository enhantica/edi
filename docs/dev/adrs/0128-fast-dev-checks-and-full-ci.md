# 0128. Fast dev checks and full CI

- **Status:** Accepted
- **Date:** 2026-12-06
- **Implementation:** 🟡 Workflow in place. Hosted timing is pending.
- **Priority:** High

This updates [ADR-0115](0115-long-lived-dev-and-stable-main.md) and keeps the shared build and shard layout in [ADR-0121](0121-ci-builds-once-then-balanced-shards.md).

## Decision

| Event | Checks |
| --- | --- |
| Push to `dev` or an ordinary same-repository pull request | Build on Linux and run lint and the selected Linux test groups. Aim for about 20 minutes. |
| `dev` schedule at 05:00 UTC, or ordinary manual dispatch | Run the full matrix on Linux, macOS, Windows and WebAssembly. The Sunday morning run includes the weekly CIF matrix. |
| Pull request from `dev` to `main` | Run the full matrix with the dev failure baseline. The release guard still checks the exact candidate. |
| Release dispatch or push to `main` | Run the full matrix and require all checks to pass. |
| Manual `pr_cadence=true` dispatch on `dev` | Time the four platform builds and test shards with the shorter Linux App and browser checks. Use the full release run for promotion. |

The fast route uses the pull request's base and tested merge tree, or the two ends of the push. Core changes select C++ and Python core tests. CLI changes select the CLI project checks. App changes select the Linux App build and its QML and native wiring checks. Lesson changes replay the CIF import lesson with its calculated-pattern assertion and run the CLI lessons. Lint runs the WebAssembly loader in Node with simulated server isolation and service-worker reload, then checks that the loader hands a small WebAssembly module to a stubbed Qt loader. Pinned Crysta inputs select the existing Linux Crysta checks. Shared inputs or an unavailable comparison select all relevant fast groups. The Linux native build runs even when a change selects no test groups.

The timing dispatch replays the same App lesson and runs the first project click in both browser delivery modes.
The Linux App Python, Qt Quick and image tiers, the complete walkthrough replay, and the WebAssembly browser
site, timing, science and observer phases run in the full nightly and release plans. An ordinary full dispatch
can rehearse those plans.

A newer push to `dev` can supersede an older push to `dev`. Full dispatches queue separately from pushes and each other is allowed to finish. GitHub starts the schedule from the default branch and dispatches the Tests workflow on `dev`, where the branch's own code runs.

In fast dev CI, a verified pre-existing pytest failure may have an exact node ID in `tools/ci/known-reds.toml`. Record the affected platforms, who will fix it, why it fails and a UTC expiry date. Tests run as usual and the report labels listed failures on the recorded platforms. An expired entry, a new failure, or a setup, collection or runner error fails CI. Remove entries when the tests recover. Nightly dev, a full dev rehearsal and the promotion pull request use
`tools/ci/known-reds-full.toml`. Each entry records the affected job, failure identity,
platform, owner, reason and UTC expiry. Crysta entries use the name of the called job,
including its matrix shard. The initial baseline includes only failures observed in both
the full run and its predecessor. Test phases, analyzer diagnostics and measured runtime
inventory gaps have distinct identities. Each check records known failures in its step
output and preserves the verdict for any unlisted failure. Jobs that fail to start or
finish remain red. The workflow compares the registry to the event base and requires a
new owner decision's commit reference for each addition. A release dispatch or main
push uses strict checks with the baselines disabled.

## Consequences

Review and the fast gate qualify changes for `dev`. Fix integration failures on `dev`. The full runs catch platform and slower integration failures before promotion, which still needs full passing results for the release candidate.
