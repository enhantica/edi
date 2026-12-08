# 0133. Reuse dev's Linux native build for focused replays

- **Status:** Accepted
- **Date:** 2026-12-08
- **Implementation:** 🟡 Workflow in place. Dev rollout is pending.
- **Priority:** High

## Decision

The Linux producer in [ADR-0121](0121-ci-builds-once-then-balanced-shards.md) already packs the Ninja build and both
doctest runners. A focused replay takes these outputs and the qualified Crysta SDK from a specified dev Tests run.
It verifies the producer and restores the native artifact against the producer commit before switching to the requested
descendant. Native replays restore Ninja's output times from the build and its dependency records so changed sources,
their dependents and the embedded commit are rebuilt. The native producer saves ccache after the build.
Dispatching on dev makes that cache available even
when the requested head is on a fix branch. The cache key includes the platform, Pixi lock, SDK pin and workflow branch.

For Python test and fixture edits, the replay switches to the requested head with the producer binaries and skips the
build. Use `no_conftest=true` for standalone pytest checks that do not need fixtures from conftest. The doctest selector
runs an existing named case, and edits to C++ tests require a native replay. Linux core, CLI and Python checks that
use the published SDK fit this route. WebAssembly and tests that need a separate Crysta source checkout use their
own jobs.

Dispatch with the registered dev workflow while the replay workflow is being introduced. Use dev to access the dev
compiler cache. Select a completed dev run that uploaded both Linux artifacts and whose head is an ancestor of your
change.

```bash
gh workflow run dev-nightly.yml -R enhantica/edi --ref dev \
  -f head=fix-branch -f dev_run=DEV_TESTS_RUN_ID -f native=true \
  -f nodes="$(cat selected-nodes.txt)"
```

In the node file, put one pytest node per line or use `doctest:unit:<filter>` or
`doctest:integration:<filter>`. Each doctest filter must select one case. Set `native=false` for Python test
and fixture edits.

## Linux desktop App

The desktop replay uses the same dispatch with `app=true`. A seed run builds the App once with the published SDK
and retains its verified Ninja tree for the next replays. Seed a common ancestor of the proposed App fixes with
`app=true`, `cold=true`, and `seed=true`. The seed runs separately from the ordinary Tests workflow, so packing
the App tree does not delay the dev test shards.

Use the seed's run ID as `app_run` in later replays. The job restores the verified tree at the seed commit,
switches to the requested descendant, and rebuilds the App incrementally. Edits to existing App source and QML
files can reuse the saved configuration when the App build key matches. Ninja checks for configuration changes.
App QtTest selectors use
`qttest:app:<function>` or `qttest:assistant:<function>`. Standalone App pytest cases use
`no_conftest=true` to skip the shared conftest that imports the separate core extension.

```bash
gh workflow run dev-nightly.yml -R enhantica/edi --ref dev \
  -f app=true -f native=true -f head=fix-branch \
  -f dev_run=DEV_TESTS_RUN_ID -f app_run=APP_SEED_RUN_ID \
  -f nodes=qttest:assistant:sessionTitlesUseAvailableColumnWidth
```
