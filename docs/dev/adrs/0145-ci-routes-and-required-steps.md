# 0145. CI routes and their required jobs and steps

- **Status:** Accepted
- **Date:** 2026-12-17
- **Implementation:** 🟡 The list and its check are in place. The shorter routes follow.
- **Priority:** High

This extends [ADR-0121](0121-ci-builds-once-then-balanced-shards.md) and [ADR-0128](0128-fast-dev-checks-and-full-ci.md).

## Context

A job or step of the release run could be renamed, removed or made conditional in a pull request that never
runs it. Nobody saw the loss until the next release run, or every later merge was refused because the merge
check still asked for the old name.

## Decision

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

## Consequences

A renamed job fails in the pull request that renames it, and nowhere else. A wanted change to a required step
costs one small extra pull request.

## Alternatives considered

- **Compare with the list in the same pull request:** the job and its entry can disappear together.
- **Keep the list where merges are checked:** it fell behind the workflows twice in one day and stopped all merges.
