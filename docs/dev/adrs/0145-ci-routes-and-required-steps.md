# 0145. CI routes, their required jobs and steps, and every test's outcome

- **Status:** Accepted
- **Date:** 2026-12-17
- **Implementation:** 🟡 The list, its check and the outcome of every test are in place, and only `dev` saves caches.
  The shorter routes follow.
- **Priority:** High

This extends [ADR-0121](0121-ci-builds-once-then-balanced-shards.md) and [ADR-0128](0128-fast-dev-checks-and-full-ci.md).

## Context

A job or step of the release run could be renamed, removed or made conditional in a pull request that never
runs it. Nobody saw the loss until the next release run, or every later merge was refused because the merge
check still asked for the old name.

A job that reached its time limit also lost the results of all its tests, so one slow part hid hundreds of
outcomes, and a part that never ran left nothing that said so.

## Decision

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
  write the same form. A Qt function has the worst outcome of its data rows.
- Tests stop 15 minutes before the job's limit, so the record is uploaded and the failures are in the log.
- A listed test with no outcome, an unfinished one, and one that ran unlisted fail `Report`. The newest attempt of
  a part counts.
- A skipped test must pass on another platform at the same commit. One that passed on that platform in the last
  accepted run may not skip there. There is no list of allowed skips.
- The Qt Quick files run one process each, so a crash costs one file.

### Builds stay warm

GitHub keeps 10 GB of caches for the whole repository and drops the least recently used. Each push to a pull request
saved its own 0.5 GB Linux cache, which pushed out the macOS and Windows caches that only the night builds renew.

- Only a run on `dev` saves a cache, and a short job at its end deletes the one it replaces
  (`tools/ci/prune_caches.py`). A pull request reads the caches of `dev` and saves none. The caches stay under 9 GB.
- A run of another branch can read only its own caches and those of `main`, so it builds cold.
- The build job of each desktop platform also hands on the moc sources the static parts read. It has most of them
  already, and the separate moc jobs took 35 to 53 minutes.

## Consequences

A renamed job fails in the pull request that renames it, and nowhere else. A wanted change to a required step
costs one small extra pull request.

## Alternatives considered

- **Save a cache per pull request and delete it when the pull request closes:** a few open ones already fill the space.
- **Compare with the list in the same pull request:** the job and its entry can disappear together.
- **Keep the list where merges are checked:** it fell behind the workflows twice in one day and stopped all merges.
