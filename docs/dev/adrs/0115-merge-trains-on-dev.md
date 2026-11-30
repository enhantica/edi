# 0115. Merge trains on `dev`

- **Status:** Accepted
- **Date:** 2026-11-30
- **Implementation:** 🟡 Partially implemented — the branch model and the route are written down; the train proof in
  the merge guard, the `merge proof` status in the rulesets and the Linux-only pull-request CI are pending
- **Priority:** High
- **Forward constraint (binding on new features):** a change reaches `main` only as the squash of a reviewed task
  pull request whose landed tree is a tree CI tested; `main` is never rewritten, and only `dev` takes a force push.

## Context

Every task used to take its own full CI round before it merged: Linux, macOS, Windows, the installers and crysta's
checks. The macOS jobs share one queue, so a round waited one to three hours, and tasks took their rounds one after another: the first ready merged first, and every later task
merged `main` and ran a full round again before its own merge. The maintainers decided on 2026-11-30 to test the
accepted tasks together, once, on an integration branch `dev`, and to merge them from that one run.

`dev` existed before as an untested preview of open work. It is not a develop branch in the sense of
[ADR-0101](0101-issue-labels.md): nothing merges from `dev` to `main`, and it is rebuilt for each train.

## Decision

1. **Three kinds of branch.**
   - `main` is the released branch: pull requests only, squash merges only, never rewritten.
   - `dev` is `main` plus the members of the current train. Before each train it is reset to `main`; it is the only
     branch a force push may move.
   - A task branch carries one task, in each repository it changes (crysta, edi and the maintainers' tooling repository
     on branches of the same name). Its pull request is reviewed and accepted on its own; the train shares only the
     CI evidence, never the review.
2. **Who rides a train.** A task joins when its review accepted its head. The train order is the order in which tasks
   became ready, ties settled by the maintainers' recorded merge order. A task accepted after the train is built joins
   the next one. A member leaves when its code fails the train run, when it conflicts with an earlier member, or when its
   head changes after the accept (a new head needs a new accept); the train is then rebuilt without it and run again.
   A train never merges part of its members on a run that tested a different set.
3. **How `dev` is built.** From `main`, one commit per member in train order. Commit *i* merges member *i*'s accepted
   head into commit *i*−1, so its tree is `main` plus members 1 to *i*. In a train with crysta members, crysta's `dev`
   is built the same way and edi's `dev` ends with one more commit that pins crysta's `dev` tip
   (`pixi run crysta-sdk-pin`), so edi's run tests the crysta the train will land. A task alone is a train of one.
4. **What the train run proves.** One CI run per repository at `dev`'s tip: in edi the full matrix, crysta's checks
   included on the SDK edi builds ([ADR-0083](0083-edi-builds-crysta-in-its-own-ci.md)); in the tooling repository its
   required jobs. The run counts only while its commit is still `dev`'s tip and its tree is that tip's tree. Every red goes to the member that owns it,
   all at once, and the train is rebuilt and run again.
5. **How a member merges.** In train order, through the merge guard, one member at a time:
   - before member *i* merges, `main`'s tree equals the tree of `dev` commit *i*−1 (the train's base for the first);
   - the member's pull request is brought up to date with `main` by merging `main` into the task branch. That merge
     adds nothing of its own, and the updated head's tree must equal the tree of `dev` commit *i*;
   - the guard then posts the commit status `merge proof` on that head, naming the train run, and squash-merges it;
   - after the merge, the landed commit's tree must equal the tree of `dev` commit *i*.

   Any difference refuses, naming the member and both trees. After the last member `main`'s tree is the tree the train
   run tested, and `main`'s own push run is read back once. A crysta member lands before the edi members that consume
   it; edi's closing pin commit is checked by the crysta tree it names, since the pinned commit changes from crysta's
   `dev` commit to the one landed on crysta's `main` while its tree stays the same.
6. **The merge rules ask for the guard's proof.** Each repository's `main` ruleset requires one status, `merge proof`,
   keeps "up to date before merging" and allows squash only. GitHub counts a commit status as a required check, so
   the guard can satisfy the rule on the exact head it proved, and a member merges with no administrator bypass. Job
   names stop being required checks: a head brought up to date has no job runs of its own, and running them again is
   the round this decision removes. A lone task gets `merge proof` from its own pull-request run, as before.
7. **CI is split by route.** A task pull request runs the Linux jobs only. The full matrix (macOS, Windows, the
   installers and crysta's checks) runs on `dev`, from a pull request `dev` → `main` that is marked ready for each train
   and closed without merging. The CI contract declares which jobs each route requires.

## Consequences

- One full CI round per train instead of one per task; the macOS queue is paid once for every accepted task.
- A red in the train costs a rebuild and a second run for every member, so a task that is often red is better merged
  alone, as a train of one.
- Accepted tasks wait for the train to be built and run, and a task accepted during a run waits for the next train.
- Any account that can write statuses can post `merge proof`, the same accounts that could bypass the rules before.
  Restricting the status to one source needs a GitHub App, which the guard does not use yet.
- The rulesets change in the same step as the guard that posts `merge proof`; until then members merge as they do now.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| GitHub's merge queue | Rejected: private repositories need GitHub Enterprise Cloud, and crysta and the tooling repository are private on the Team plan; a queue is per repository, while a crysta change is tested only by edi's run; and every workflow would have to run on `merge_group`. |
| Keep the job names as required checks and run them again on each updated head | Rejected: that is the per-task round the train removes. |
| Drop "up to date before merging" and merge on GitHub's test merge | Rejected: a lone task could then merge a head behind `main` that no run tested, and the test merge is computed by GitHub when asked, not proven by a run. |
| Remove the check rule and rely on the guard alone | Rejected: nothing on GitHub would then stop a merge made outside the guard. |
| Administrator merge, citing the train run | Rejected as the route: a bypass skips every rule, not only the checks. It stays the fallback while the rulesets still name job checks. |
| A full CI round per task after merging `main` | Replaced: the round per task is the cost this decision removes. |
