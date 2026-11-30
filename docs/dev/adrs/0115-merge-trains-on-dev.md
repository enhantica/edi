# 0115. Merge trains on `dev`

- **Status:** Accepted
- **Date:** 2026-11-30
- **Implementation:** 🟡 Partially implemented — the branch model and the route are written down; the train proof in
  the merge guard, the `merge proof` status in the rulesets and the Linux-only pull-request CI are pending
- **Priority:** High
- **Forward constraint (binding on new features):** a change reaches `main` only as the squash of a reviewed task
  pull request, merged as one step of a train whose final tree is the tree CI tested; `main` is never rewritten, and
  only `dev` takes a force push.

## Context

Every task used to take its own full CI round before it merged: Linux, macOS, Windows, the installers and crysta's
checks ([ADR-0112](0112-crysta-checks-run-in-edi-ci.md)). The macOS jobs share one queue, so a round waited one to three
hours, and tasks took their rounds one after another: the first ready merged first, and every later task merged `main`
and ran a full round again before its own merge. The maintainers decided on 2026-11-30 to test the accepted tasks
together, once, on an integration branch `dev`, to merge them from that one run, and to run only the Linux jobs on task
pull requests.

`dev` existed before as an untested preview of open work. It is not a develop branch in the sense of
[ADR-0101](0101-issue-labels.md): nothing merges from `dev` to `main`, and it is rebuilt for each train.

## Decision

1. **Three kinds of branch.**
   - `main` is the released branch: pull requests only, squash merges only, never rewritten.
   - `dev` is `main` plus the members of the current train. Before each train it is reset to `main`; it is the only
     branch a force push may move.
   - A task branch carries one task, in each repository it changes (crysta, edi and the maintainers' tooling repository
     on branches of the same name). Its pull request is reviewed and accepted on its own.
2. **Two CI routes, two required sets.** A task pull request runs the **task route**: in edi the Linux jobs (crysta's
   checks among them when crysta's inputs changed), in the tooling repository its full set. The review accepts a task on
   its code and on a green task route at the accepted head. The **train route** is the full matrix (macOS, Windows, the
   installers, crysta's full set) at `dev`'s tip; it is a condition of the merge, not of the accept. The CI contract
   declares each route's required jobs. A task alone rides a train of one, so every task merge has a full-matrix run
   behind it.
3. **The member is its prepared pull request.** When a task is accepted, its close-out (tracker flips, ledger rows,
   coordination fold) is committed to its branches, and the ship check passes at those heads. Those heads, one per
   repository, are the member's **candidates**, recorded when the train is built. During the train a candidate changes
   in one way only: a merge of `main` into it that adds nothing of its own, whose resulting tree must equal the tree
   of the member's `dev` commit. Any other change to a candidate takes the member out of the train.
4. **Who rides a train.** Accepted members, in the order in which they became ready, ties settled by the maintainers'
   recorded merge order. At most one member per train changes crysta, because an edi head pins one crysta commit: that
   member's edi candidate already pins its own crysta head (ADR-0112), and that head must already contain crysta's
   `main`, so the crysta tree edi tested is the tree crysta lands. A second crysta change waits for the next train.
   A task accepted after the train is built joins the next one.
5. **How `dev` is built.** From `main`, one merge commit per member in train order: commit *i* merges member *i*'s
   candidate into commit *i*−1. A member whose merge does not apply cleanly (`git merge-tree`) leaves the train; its
   owning lane resolves the conflict on its branch, which needs a new accept, and it rides a later train. Nothing is
   resolved on `dev` alone, so every `dev` tree is a tree the members' own pull requests can reach. No train-only
   commit exists: the edi pin on `dev` is the crysta member's own pin.
6. **What the train run proves, and what it does not.** One CI run per repository at `dev`'s tip proves the final tree
   of the train, and counts only while its commit is still `dev`'s tip and its tree is that tip's tree. It does not
   prove the trees in between: `main` passes through `dev` commits 1 to *k*−1 while the members merge, and none of those
   trees was run. They are bounded instead: the members merge in one uninterrupted sequence under one ship lease, with
   no other merge and no release in between, and the runs `main`'s pushes start at those prefixes are not evidence.
   A train that stops after member *j* < *k* leaves `main` at an untested tree, so the next step is a full run at `main`,
   and nothing else merges until it is read.
7. **How a member merges.** In train order, one member at a time, all inside one ship lease:
   - `main`'s tree equals the tree of `dev` commit *i*−1 (the train's base for the first);
   - the candidate is brought up to date by merging `main` into it, and the updated head's tree equals the tree of
     `dev` commit *i*;
   - GitHub's merge preview of the pull request (`refs/pull/<n>/merge`) has that same tree, so the squash is proven
     before it lands;
   - the guard posts `merge proof` on the head and squash-merges it;
   - the landed commit's tree equals the tree of `dev` commit *i*.

   Any difference refuses, naming the member and both trees. After the last member `main`'s tree is the train run's
   tree; `main`'s own push run is read back once, and only then are the members' sessions closed. A crysta member lands
   before the edi members, and its head is tagged `build-<sha>` first (ADR-0112), so the edi pin keeps resolving.
8. **The merge rules ask for the guard's proof, and the proof does not outlive the train.** Each repository's `main`
   ruleset requires one status, `merge proof`, keeps "up to date before merging" and allows squash only. GitHub counts a
   commit status as a required check, so the guard satisfies the rule on the exact head it proved and no member needs an
   administrator bypass. Job names stop being required checks: a head brought up to date has no job runs of its own.
   A status stays on its commit until replaced, so the guard limits where a success can stand:
   - it posts the success inside the ship lease, immediately before its merge call;
   - when the merge does not land, it replaces the success with `error` before releasing the lease;
   - acquiring the lease first replaces every `merge proof` success on an open pull request's head with `error`, which
     covers a guard that was killed between the two;
   - resetting `dev` or removing a member needs the lease, so it does the same first.

   What remains is a merge made by hand between a killed guard and the next lease, the same exposure as an
   administrator merge today.

## Consequences

- One full CI round per train instead of one per task; the macOS queue is paid once for every accepted task.
- A red in the train costs a rebuild and a second run for every member, so a task that is often red is better merged
  alone, as a train of one.
- Accepted tasks wait for the train to be built and run, and a task accepted during a run waits for the next train.
- One crysta change per train, and a conflict between members sends the later member back to its lane.
- `main` holds untested prefix trees for the minutes the train takes to merge; a stopped train is followed by a run at
  `main` before anything else.
- Any account that can write statuses can post `merge proof`, the same accounts that could bypass the rules before.
  Restricting the status to one source needs a GitHub App, which the guard does not use yet.
- The rulesets change in the same step as the guard that posts `merge proof`; until then members merge as they do now.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| GitHub's merge queue | Rejected: private repositories need GitHub Enterprise Cloud, and crysta and the tooling repository are private on the Team plan; a queue is per repository, while a crysta change is tested only by edi's run; and every workflow would have to run on `merge_group`. |
| A full run at every `dev` commit | Rejected as the default: *k* runs in the one macOS queue cost what the per-task rounds cost. It stays the answer for a train that stopped midway. |
| A train-only pin commit on edi's `dev` | Rejected: no member lands it, so the tested edi tree would differ from every landed one. |
| Several crysta members, edi re-pinned on `dev` | Rejected: the re-pin is a change to each member's edi branch after its accept. |
| Keep the job names as required checks and run them again on each updated head | Rejected: that is the per-task round the train removes. |
| Drop "up to date before merging" and merge on GitHub's merge preview alone | Rejected: a lone task could then merge a head behind `main` that no run tested. |
| Remove the check rule and rely on the guard alone | Rejected: nothing on GitHub would then stop a merge made outside the guard. |
| Administrator merge, citing the train run | Rejected as the route: a bypass skips every rule, not only the checks. It stays the fallback while the rulesets still name job checks. |
