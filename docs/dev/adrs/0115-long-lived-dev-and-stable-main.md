# 0115. A long-lived `dev` branch and a stable `main`

- **Status:** Accepted
- **Date:** 2026-11-30
- **Implementation:** 🟡 Partially implemented — task pull requests into `dev` run the Linux jobs, the full CI is requested
  once per `dev` head, and the release command proves points 5–7 and 9; the rulesets' `release proof` requirement, applied
  on the maintainers' go, and the release planner reading `dev` are pending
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
   - in edi, a commit whose only change is the one `CRYSTA_COMMIT = "<sha>"` line in `pixi.toml` (point 7).

   A task merged more than once must have each earlier merged head inside its later ones, so its last merged head
   carries everything it put into `dev`. Anything else, a hand resolution on `dev` among them, refuses.
6. **A release moves `dev` to `main`, on evidence for that exact head.** For each release a fresh `dev` -> `main` pull
   request is opened. The release is allowed only when all hold at the head `H` of `dev` being released:
   - that pull request's own run ran at `H` against the proved `main` (the run lists that pull request and that base;
     a dispatched run is a diagnostic, never this evidence), and every job of the full matrix (macOS, Windows, the
     installers, crysta's full set) is green in it;
   - `dev` is still at `H`, and `main` is an ancestor of `H`;
   - every task with a merge in point 5's walk has a well-formed review accept as its latest verdict in the ledgers at
     the live head of the tooling repository's `main`, resting on a well-formed CI green row at the same commit,
     written before it and attesting the repository head's tree; the head of that task last merged into `dev` differs from the accepted source only on paths
     no test reads. The accepted source is the accepted commit for the tooling repository, and for crysta and edi the
     head that green row names for the repository. A reverted task still needs its accept: its merge stays in the walk;
   - every entry of the walk is of a kind point 5 allows.

   The proof is computed when the release merges, never stored. The release command takes only a `dev` -> `main` pull
   request from the same repository, holds the ship lease, and first withdraws any `release proof` success left on an
   open release pull request. It proves all of the above, and for edi the installers' run on the same pull request,
   checks that GitHub's merge preview has `H`'s tree on the proved `main`, posts the commit status `release proof` on
   `H`, squash-merges bound to `H` (`--match-head-commit`), and then requires the pull request to be merged with a
   landed commit whose parent is the proved `main` and whose tree is `H`'s. Whenever it stops before that, a stop
   signal included, the status is replaced with `error`. Only a crash of the machine between posting and merging can
   leave a success behind; the next release command withdraws it first. Each repository's `main` ruleset requires
   `release proof` (edi also the full matrix's jobs), keeping "up to date before merging", so an ordinary merge of a
   green `dev` cannot land. Any account that can write statuses could still post it, so the requirement is applied only
   with the status restricted to one expected source, a GitHub App the release command posts through; until that App
   exists the switch stays off and releases are made only by the release command. There is no administrator route: crysta's first release waits until its retired checks
   leave its ruleset (ADR-0112's cutover) and `release proof` replaces them. `main` is then merged back into `dev`; that
   merge adds nothing. The first release from `dev` is 26.18, after the maintainers are asked, and it also waits for
   the release planner to read the tasks merged into `dev` in the released interval (point 9).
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
