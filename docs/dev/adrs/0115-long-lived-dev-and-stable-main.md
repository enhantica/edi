# 0115. A long-lived `dev` branch and a stable `main`

- **Status:** Accepted
- **Date:** 2026-11-30
- **Implementation:** 🟡 Partially implemented — task pull requests into `dev` run the Linux jobs, the full CI is requested
  once per `dev` head and the release proof checks the live head and every accept; the check of what `dev` may contain
  (point 5) is still done by hand
- **Priority:** High
- **Forward constraint (binding on new features):** `main` changes only by a release: the squash of `dev` after `dev`'s
  full CI is green at its head and every task merged into `dev` since the last release has its review accept. No task
  merges into `main` directly, and `main` is never rewritten.

## Context

Every task used to take its own full CI round before it merged into `main`: Linux, macOS, Windows, the installers and
crysta's checks ([ADR-0112](0112-crysta-checks-run-in-edi-ci.md)). The macOS jobs share one queue, so a round waited one
to three hours, and tasks took their rounds one after another, each merging `main` and running a full round again before
its own merge. Conflicts between tasks surfaced only at the end, one task at a time.

The maintainers decided on 2026-11-30 to keep `main` stable and released, and to integrate on a long-lived `dev` that
may be red while it is being fixed: tasks merge into `dev` as soon as their code is done, conflicts are solved there,
early, and `dev` reaches `main` only when it is green and every task in it is accepted.

`dev` is not a develop branch in the sense [ADR-0101](0101-issue-labels.md) rejected: it carries no release branches
and no backmerges of hotfixes; the labels and the release plan still read pull requests into `main`.

## Decision

1. **Three kinds of branch.**
   - `main` is the released branch: pull requests only, squash merges only, never rewritten. It changes only by a
     release (point 5).
   - `dev` is long-lived and never reset. It holds `main` plus every task merged since the last release, and it may be
     red.
   - A task branch carries one task, in each repository it changes (crysta and edi on branches of the same name). It
     merges `dev` into itself regularly.
2. **A task merges into `dev` when its code is done.** Its pull request targets `dev` and runs the Linux jobs only
   (crysta's checks among them when crysta's inputs changed). When they are green the task is merged into `dev` with a
   merge commit, without waiting for a full CI round or for its review accept. A task that merges later solves any
   conflict in its own branch, by merging `dev` first; nothing is resolved on `dev` itself. Later fixes and review
   changes reach `dev` the same way, as further merges of the task branch.
3. **`dev` may be red, and each task fixes its own reds.** A full CI run on `dev` is requested at its head when tasks
   have merged into it. Every red goes to the task that owns it, which fixes it on its branch and merges again.
4. **The review is unchanged.** Each task still needs its own review accept, given on its code and its green Linux jobs
   at the accepted head. A task merged into `dev` and not yet accepted holds the next release, nothing else.
5. **What `dev` may contain.** Every commit `dev` gains between releases is one of three: a merge of a task branch
   that git made without a resolution (an empty combined diff), so all code in `dev` is code of a task branch; a pin
   commit that changes only edi's crysta pin lines (point 7); or the merge of `main` back into `dev` after a release,
   which adds nothing.
6. **A release moves `dev` to `main`, on evidence for that exact head.** It is allowed only when all hold at the head
   `H` of `dev` being released:
   - the full CI run of the `dev` → `main` pull request ran at `H`, and every job of the full matrix (macOS, Windows,
     the installers, crysta's full set) is green in it;
   - every task merged into `dev` since the last release has its review accept, and the head of that task last merged
     into `dev` is the accepted head or differs from it only by changes that cannot break a test (the ship rule's inert
     paths). Fixes and conflict resolutions are made in the task branches (point 2), so the accept covers them;
   - every commit since the last release is of a kind point 5 allows.

   The proof is computed when the release merges, never stored: the merge call names `H`, and GitHub refuses it if
   `dev` moved. A release that does not land is proven again from the start. The pull request is squash-merged, and
   since `H` contains `main`, `main`'s tree is `H`'s tree, the tree the full run tested. `main` is then merged back into
   `dev`; that merge adds nothing and keeps `dev` up to date with `main`, as the rulesets' "up to date before merging"
   asks for the next release. edi's required checks are the full matrix's jobs at `H`, so its release needs no
   administrator bypass and no status outlives its head. crysta's required checks still name its own retired jobs
   until they move to edi's evidence with ADR-0112's cutover; until then crysta's release is the maintainers' recorded
   administrator merge over checks that cannot run, on the same proof. The first release from `dev` is 26.18, after the maintainers
   are asked.
7. **crysta in a release: edi tests crysta's `dev` head, and crysta releases first.** Before the full run used for a
   release, edi's `dev` is pinned to the head `C` of crysta's `dev` (`pixi run crysta-sdk-pin C`); `C` is tagged
   `build-<sha>` so the pin keeps resolving after crysta's squash (ADR-0112). The run's crysta subject lines must name
   `C` and its tree, and crysta's `dev` must still be at `C` when it is released. crysta is released first, by the same
   squash, so crysta's `main` gets `C`'s tree, the crysta source edi tested; the edi release then moves edi `main`'s pin
   to `C`. A release that stops between the two leaves both `main` branches stable: edi's `main` still pins the
   crysta commit of the previous release, which is still tagged. The edi release is then finished on the same run if
   edi's `dev` is still at the head it tested, and run again otherwise; crysta's `dev` takes the merge of crysta's
   `main` meanwhile, which adds nothing.
8. **Hotfixes.** A fix `main` needs before the next release goes into `dev` like any task and is released with it. A
   change straight to `main` is the maintainers' exception, followed by merging `main` into `dev`.

## Consequences

- Conflicts surface when a task merges into `dev`, one small merge at a time, not all at the end.
- The macOS queue is paid once per full run on `dev`, not once per task.
- `dev` can be red for a while; the work to keep it green is the owning tasks', and a red `dev` holds only the release.
- A task that is never accepted blocks the release until its merge into `dev` is reverted; reverting it is a merge into
  `dev` like any other.
- Between releases `main` carries none of the new work; a preview of `dev` is published separately.
- `main` gets one squash commit per release, so a task's own commits stay in `dev`'s history.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Merge trains: `dev` reset per train, members merged into `main` one by one | Replaced (2026-11-30): each member needed its tree proven against an untested prefix, conflicts still surfaced at the end, and the reset threw away resolved work. |
| GitHub's merge queue | Rejected: private repositories need GitHub Enterprise Cloud, and crysta is private on the Team plan; a queue is per repository, while a crysta change is tested only by edi's run. |
| A full CI round per task before it merges into `main` | Replaced: the round per task is the cost this decision removes. |
| Squash tasks into `dev` | Rejected: a task merges into `dev` more than once, and a squash would make every later merge of the same branch conflict. |
