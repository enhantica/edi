# 0115. A long-lived `dev` branch and a stable `main`

- **Status:** Accepted
- **Date:** 2026-11-30
- **Implementation:** 🟡 Partially implemented — task pull requests into `dev` run the Linux jobs, the nightly dispatch
  retries the full CI until it passes at the `dev` head; until the release proof and command (points 5–7, drafted, not finished) and the release App with
  its `main` protection are done, a release is the owner-approved hand release of point 6, and the release planner
  reading `dev` is pending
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
   - The maintainers' tooling repository has no `dev` integration. Its task branches carry each task's own identity
     record, coordination notes and ledgers, which differ between tasks by design, so its pull requests merge into its
     own `main` after their accept, as before; its `dev` branch is not used.
2. **A task merges into `dev` when its code is done.** Its pull request targets `dev` and runs the Linux jobs only
   (crysta's checks among them when crysta's inputs changed). When they are green at its head, proven from that run, the
   task is merged into `dev` with a merge commit bound to that head (`gh pr merge --merge --match-head-commit`), without
   waiting for a full CI round or for its review accept. A crysta change is proven by the edi pull request into `dev`
   that pins it. A task that merges later solves any
   conflict in its own branch, by merging `dev` first; nothing is resolved on `dev` itself. Later fixes and review
   changes reach `dev` the same way, as further merges of the task branch.
3. **`dev` may be red, and each task fixes its own reds.** A full CI run on `dev` is requested at its head when tasks
   have merged into it. Every red goes to the task that owns it, which fixes it on its branch and merges again.
   Pushes to `dev` share a branch-specific group, where each push cancels the running test and replaces the waiting
   run for an older head. Pushes to `main` keep their queue with installer release qualification.
4. **The review is unchanged.** Each task still needs its own review accept, given on its code and its green Linux jobs
   at the accepted head. A task merged into `dev` and not yet accepted holds the next release, nothing else.
5. **What `dev` may contain.** Following first parents from `dev`'s head back to the last promoted `dev` head exactly
   (the head of the `dev` -> `main` pull request whose squash is `main`'s tip, with the same tree; before the first
   release, `dev`'s merge base with `main`), every entry is one of four, each checked by the release proof:
   - a task merge: the merge commit of a merged, same-repository pull request from a task branch into `dev`, its second
     parent that pull request's head, and its tree the tree git makes merging that head into the entry before it,
     without help, up to paths no test reads;
   - a merge of `main` back into `dev`, which leaves the tree unchanged;
   - a change only to paths no test reads (the ship rule's predicate, renames counted as two paths);
   - in edi, a commit whose `pixi.toml` is its parent's with the one in-place `CRYSTA_COMMIT = "<sha>"` substitution the
     pin writer makes, and nothing else (point 7).

   A task merged more than once must have each earlier merged head inside its later ones, so its last merged head
   carries everything it put into `dev`. Anything else, a hand resolution on `dev` among them, refuses.
6. **A release moves `dev` to `main`: one candidate, one source rule, one route.** For each release a fresh `dev` ->
   `main` pull request is opened. The release command and its proof described here are not finished. Until they are,
   a release is made by hand: the maintainers write a checklist with its evidence (the full run of each `dev` -> `main`
   pull request green at the exact `dev` heads, every task in the release accepted, edi's crysta pin naming crysta's
   tagged `dev` head, both heads unchanged since that run), the owner approves it, and each pull request is
   squash-merged by hand bound to its checked head, crysta first. The ordinary merge tool refuses a `dev` -> `main`
   pull request.

   **One candidate.** The release command freezes one candidate when it starts: the pull request, its head `H` and base
   `main`, the runs that prove it, and for a crysta release edi's release pull request and head. It also freezes one
   ledger revision, the live head of the tooling repository's `main`. Every check reads only that record. crysta is
   proven by exactly that edi head, never by an edi pull request looked up again. Immediately before merging, the
   command reads GitHub again and refuses if any part moved: the pull request's head or base, `dev`, `main`, the
   tooling repository's `main`, or edi's release head. The merge itself is bound to `H` (`--match-head-commit`) and
   must then land on that `main` with `H`'s tree. The proof requires:
   - the pull request's own run at `H` against that `main` (it lists the pull request and that base; a dispatched run is
     a diagnostic, never this evidence), every full-matrix job green, and for edi the installers' run, bound the same
     way;
   - `dev` at `H` and `main` an ancestor of `H`, and point 5's walk;
   - for every walked task, the tooling repository's ship rule at the frozen ledger revision. The latest review verdict
     is a well-formed accept, and the last well-formed CI-form green of that accept's review cycle resolves it, an
     ancestor of the accepted commit. For crysta and edi, the accepted source is the head that green row's `ci` clause
     names with an attested tree. The task's last merged head differs from that source only on paths no test reads. A
     reverted task still needs its accept: its merge stays in the walk.

   **One route.** `main` can be updated only by a dedicated release GitHub App. Each repository's `main` ruleset
   restricts updates and names that App as its only bypass actor, with no administrator or role bypass, and the release
   command merges with the App's token. So no ordinary merge, interrupted attempt or stale status can land a release;
   no status is posted at all. The command refuses unless that protection is live on GitHub and the App's token is
   present, so until the maintainers have created the App and applied the protection, no release is made. The tooling
   repository is never released this way. `main` is then merged back into `dev`; that merge adds nothing. The first
   release from `dev` is 26.18, after the maintainers are asked, and it also waits for the release planner (point 9).
7. **crysta in a release: edi tests crysta's `dev` head, and crysta releases first.** Before the full run used for a
   release, edi's `dev` pins crysta's `dev` head `C` (`pixi run crysta-sdk-pin C`), tagged `build-<sha>` so the pin keeps
   resolving after crysta's squash (ADR-0112). The run's crysta subject lines must name `C` and its tree.
   - When crysta has new content (its `dev` tree differs from its `main` tree), crysta is released first, at `C`. Before
     crysta's squash the release command proves edi's whole release too (its run, its walk and its accepts), with only
     crysta's landing still pending, installers included, so crysta never lands while edi's release could not follow.
   - edi's release accepts the pinned `C` only when `C`'s tree is crysta `main`'s CURRENT tree and `build-<sha>` names
     `C`, checked at edi's merge. That holds after crysta's release, when crysta has nothing new, and when an earlier
     release stopped after crysta; a merge of crysta's `main` back into its `dev` changes the sha, not the tree, so edi
     keeps the tagged `C` it tested. The edi release moves edi `main`'s pin to `C`.

   A release that stops between the two leaves both `main` branches stable: edi's `main` still pins the previously
   released crysta, which is still tagged. The edi release is finished on the same run if edi's `dev` is still at the
   head it tested, and on a new run otherwise.
8. **Hotfixes go through `dev`.** A fix `main` needs goes into `dev` like any task and is released with what `dev`
   holds. No change goes to `main` any other way.
9. **Task evidence on `dev`, and the release notes.** A task's crysta change is proven by its edi pull request into
   `dev`, open or merged, whose run built that crysta head; the tooling repository's task ship requires the task's
   crysta and edi heads to be inside `dev`, not `main`. edi's release notes come from the tasks merged into `dev` in the
   released interval, read by the release planner (`tools/release/`); that change belongs to the release process, and
   the first release waits for it.

### Platform selection for task pull requests

A task PR includes Linux and adds the macOS SDK, build, test and static jobs when a macOS path
or a shared source containing macOS-specific code changes. Lockfiles, shared CMake and the
desktop packaging configuration also request macOS. An unobservable comparison requests macOS.
Windows still runs on the full cadence. The browser has its own affected-input filter.

## Consequences

- Conflicts surface when a task merges into `dev`, one small merge at a time, not all at the end.
- The macOS queue is paid once per full run on `dev`, not once per task, and installers are qualified once per release.
- `dev` can be red for a while; the work to keep it green is the owning tasks', and a red `dev` holds only the release.
- A task that is never accepted blocks every release that would carry its merge, a revert included, until it is
  accepted.
- Between releases `main` carries none of the new work; a preview of `dev` is published separately.
- `main` gets one squash commit per release, so a task's own commits stay in `dev`'s history.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Merge trains: `dev` reset per train, members merged into `main` one by one | Replaced (2026-11-30): each member needed its tree proven against an untested prefix, conflicts still surfaced at the end, and the reset threw away resolved work. |
| GitHub's merge queue | Rejected: private repositories need GitHub Enterprise Cloud, and crysta is private on the Team plan; a queue is per repository, while a crysta change is tested only by edi's run. |
| A full CI round per task before it merges into `main` | Replaced: the round per task is the cost this decision removes. |
| Squash tasks into `dev` | Rejected: a task merges into `dev` more than once, and a squash would make every later merge of the same branch conflict. |
