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
| `dev` schedule at 05:00 UTC, ordinary manual dispatch, or a release or macOS dispatch | Run the route [ADR-0147](0147-ci-routes-and-required-steps.md) gives it. |
| Release pull request from `dev` to `main` | Run the content check. The release guard still checks the exact candidate. |
| Manual `pr_cadence=true` dispatch on `dev` or a `next-*` branch | Run the pull request route with every fast group selected, to time the longest pull request. It proves nothing for promotion. |

The fast route uses the pull request's base and tested merge tree, or the two ends of the push. Core changes select C++ and Python core tests. CLI changes select the CLI project checks. App changes select the Linux App build and its QML and native wiring checks. Lesson changes replay the CIF import lesson with its calculated-pattern assertion and run the CLI lessons. Lint runs the WebAssembly loader in Node with simulated server isolation and service-worker reload, then checks that the loader hands a small WebAssembly module to a stubbed Qt loader. Pinned Crysta inputs select the existing Linux Crysta checks. Shared inputs or an unavailable comparison select all relevant fast groups. The Linux native build runs even when a change selects no test groups.

The timing dispatch replays the same App lesson and runs the first project click in both browser delivery modes.
The Linux App Python, Qt Quick and image tiers, the complete walkthrough replay, and the WebAssembly browser
site, timing, science and observer phases run in the full nightly and release plans. An ordinary full dispatch
can rehearse those plans.

A newer push to `dev` or to a pull request replaces the older Tests run of the same branch or pull request. No other run waits for a Tests run: crysta's archives come from the Crysta pin workflow, whose runs are not cancelled, because another branch may wait for them. Full dispatches queue separately from pushes and each other is allowed to finish. GitHub starts the schedule from the default branch and dispatches the Tests workflow on `dev`, where the branch's own code runs.

In dev CI, a verified pre-existing pytest failure may have an exact node ID in `tools/ci/known-reds.toml`. Record the affected platforms, who will fix it, why it fails and a UTC expiry date. Tests run as usual and the report labels listed failures on the recorded platforms. A new failure, or a setup, collection or runner error fails CI. From its expiry date an entry no longer excuses its own test; the other entries still hold. Remove entries when the tests recover. An entry expires after at most 30 days, and the release candidate reads the list too (ADR-0147).

## Consequences

Review and the fast gate qualify changes for `dev`. Fix integration failures on `dev`. The full runs catch platform and slower integration failures before promotion, which still needs full passing results for the release candidate.
