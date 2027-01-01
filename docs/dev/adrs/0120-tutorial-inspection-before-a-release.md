# 0120. Tutorial inspection before every release

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** 🟡 In progress — the replay's covering check, the executed notebooks and the command-line runs;
  the inspector briefs and the release checklist entry follow
- **Priority:** High

Amends [ADR-0119](0119-lesson-records.md) (how lessons are checked) and [ADR-0115](0115-long-lived-dev-and-stable-main.md)
(what a release runs first).

## Context

A lesson runs in three interfaces from one record (ADR-0119): the app's built-in tutorial, a Python notebook and a
command-line page. The tours run in the app only. Each can pass its own check and still mislead a learner: a card
points at a toolbar rather than at the chart it describes, or covers the points it asks the learner to judge. A step
says χ² 2.51 where the fit shows 2.39. The CLI page lists a step the CLI cannot do. Two list entries name the same
thing in two ways. Reviewing captures, notebooks and command output by eye found such defects in every round, and the
same class kept coming back in lessons not yet looked at.

## Decision

1. **Before every release**, after `dev` is green and before the release pull request (ADR-0115 point 5), every lesson
   and every tour is replayed on the release candidate:
   - every app tutorial is walked by Next alone, with a settled capture of each card at 1440×900 and 1024×700
     in the light theme, and the assistant lessons also have a walk with a connected provider;
   - every lesson notebook is executed with its outputs kept (`website/run_notebooks.py --lessons`);
   - every lesson's command-line steps are run with their real output (`tools/docs/lesson_cli.py`).
2. **The replay checks the visible geometry.** On the first settled frame after Next, the card is fully opaque.
   The arrow is a small triangle of fixed height and width. The card moves and the arrow slides along its straight
   edge so the tip touches the midpoint of the outline's facing edge. The walk checks the arrow size and a tip within
   2 px of that midpoint from the SVG path given to the renderer. Every control named for reading in the current
   card must resolve to a visible element. The outline is a 2 px line completely outside its element (the owner,
   2026-12-29, replacing 2 px in): 1 px clear of an element that draws a box, and 4 px clear of one that is only text
   or icons, across no wider than its text and icons, unless it draws a tick or a circle beside its text or is a row
   as wide as its menu, which is framed whole. A control and the text that names it share one frame: the text beside a
   tick, the label above a field, and the name in front of a value on the Project page. The arrow still points at
   the control itself. A box is one the element always draws, a table's border included, not one that shows under the
   pointer. Its corners are concentric with the element's. At the border of the window, or of the open menu a row is in,
   a side without room stops there and is drawn whole, over the outermost 2 px of the element, while the other
   sides stay outside; its corners are square, but in a rounded window corner it takes that rounding. An element cut by
   its scrolling area is
   framed around its visible part. A step on a view of the main area as a whole (Structure, Pattern, Meas vs calc,
   Correlations, Stacked, Map, Evolution) frames everything from the tabs down to the status bar, with the selector, the toolbar and the buttons
   at the bottom left (the owner, 2026-12-29): the view fills that area, so all four sides of the line lie just inside its edges
   and cover neither tabs, sidebar nor status bar. The item that stands for its whole view says so (`standsForView`) and
   the main view gives the area (`MainView.pane`). The Text tab and the report fill their pane the same way and are framed
   as their own area; a figure inside the report is a part. Such a step is shown once its area is, also in a window so low
   that the plot in it has no room and is not drawn; a part (`partOfView`) less than half in sight gives its view the frame.
   When the view has the frame but what the step names cannot be read there (less than half in sight, or a plot under
   four lines of text), the card adds "Make the window larger to see this." until the window is large enough. In a
   window narrower than the usual card a long text may take the window's width, so that it fits beside the view. A text
   about one part (the difference, the ticks, a selector) points at that part. A step on one part of a view keeps the frame around that part,
   held by the same area. Where its line would cross the buttons at the bottom left it ends above them, or starts at their right
   where that would take more than a third of its height. One function gives the frame for every element (`TutorialPanel.frameAround`), and
   the arrow and the card's distance start from the frame. It follows rows and dialogs as they move during layout and
   leaves content readable. The walk also checks that the
   card leaves the target and the controls used by this and the next step visible. The project heading, chart toolbar
   controls, parameter filters and table labels keep their visible space. Layout gaps can hold the card. The app first tries empty
   space, then empty plot area, then unused controls. Placement reads the view and sidebar on screen. In
   a small window the step brings the side its control is on (ADR-0103 W7). A chart tab can use either side
   when a card below it would hide the toolbar. When a preferred side has no room, try the other facing edges.
   The card stays anchored to the same midpoint as its rendered height changes when text reflows. The learner can move the card by its header grip.
   Try a wider or narrower card with the same font. The card floats over the current layout. Its placement never
   reserves space, moves or resizes a widget, changes padding, or scrolls a page. Step setup opens the named page
   or tab and brings its target into view before placement. A step that teaches opening a group leaves that action
   to the learner if the group is closed.
   The walk measures the settled page before and after the card appears, without taking any lesson action between
   the two measurements. The app bar, page, sidebar, status bar and any open dialog must have identical widget
   geometry in both frames.
   Beside a dialog, the card wraps to fit the free side of the window when at least 12 em are available.
   When no arrow fits otherwise, the card may lie over the toolbar, filters, labels and bar buttons its step does not
   use, then over other rows of the target's table or the empty space of its dialog, and as a last resort over the
   other controls its dialog holds or the next step uses, but not where the target's own list opens. A card never lies
   over what its own step asks to read: there the arrow gives way, and the outline still marks the target. In tight
   space, the card can scroll. The walk records a missing arrow as a placement failure.
   A card that points at its unmoved control and covers no more than it did stays where it is. It moves only for a
   place that is strictly better by these rules, never for another as good.
   The **Free** and **Fixed** options are clickable across the popup, with the text inset inside the row.
   Empty space inside a modeless tool can hold the card if the tool's title, controls, labels and populated results
   stay clear. Keep automatic parameter controls clear where they remain visible beside the assistant pane.
   A card dragged away loses its arrow. The outline pulses once on release, and Next places the card by the new target.
   Wherever its place comes from (the search, a drag, a new window size), a card stays inside the window, between the app
   bar and the status bar, and off its target and all the step reads; one check decides (`TutorialPanel.keepsClear`). A
   dragged card and a card beside a whole view keep off the tabs too. Beside a view that fills the page, as in a small
   window, no such place is left. There, and only there, the card stands inside the frame of its own step: over the view's
   selector, toolbar and buttons, but over none of its plots, nothing the step reads, no bar and no tab. It has no arrow,
   as the frame is around it, and shows at least two lines of its text. The walk allows a card without an arrow, over its
   framed view, in this one case, and checks the plots instead (`TutorialPanel.insideView`). A step whose text sends the
   learner to the toolbar or selector lists that control in `reads`; `tools/docs/card_targets.py --check` refuses one
   that does not. Where that leaves no place either, as on the Structure, Text and report views, which fill theirs, the
   card stands over a bar, leaves the data in sight and says "Make the window larger to see this." In a card lower than
   its text the title and the buttons stand still and the text between them scrolls. The
   introduction and the last card are never wider or higher than the window, and a longer text scrolls in them.
   Pages have views and Text tabs of the same names: the frame goes only around the one on the step's own page and tab.
   On another page the card says which page to open.
   The walk also fails a card that points at a group in place of the control its step names, and
   `tools/docs/card_targets.py --check` refuses a card whose target is a group while its step asks for an action.
   A tutorial starts with the workflow sidebar visible. A connected assistant stays signed in and opens when the
   learner reaches the step that uses it.
3. **Every card points at exactly the control its text names**, outlined and with the pointer on it: a button, field,
   table cell or column, tab, menu, dialog, status-bar item or chart plot. A sidebar group is the target only when the
   step is about the group itself; when the control is folded or scrolled away, the tutorial unfolds or scrolls first.
   When a chart toolbar moves the control into **More chart options**, reveal that menu and point at the visible copy.
   The card's title says the action. A card is laid out as one small muted header row (the section name and Step N of
   M), a thin line, then the instruction as its main, larger text. Its colours are the theme's amber tokens
   (`AppColors.calloutBackground`, `calloutBorder`, `calloutHeader`). The light theme uses cream `#FFF2DC` and
   the dark theme uses `#5E4522`, a 1 px `#E9A23B` border and `#C9A46A` header text. The instruction uses the
   ordinary text colour. The target outline and header divider use the border colour. The navigation icons match
   the status bar's size and use the header's colour. Hover, press and keyboard focus use `calloutButtonHover`
   (`#F6DEB8` in light, `#785830` in dark). The vertically centred grip says **Drag to move**. The card sits
   above the status bar and below the app bar.
   It has no arrow or outline when the step uses no visible control. Modal dialogs appear above the card.
4. **Three inspectors run in parallel**, one per interface: the app captures, the executed notebooks and the command-line
   runs. Each reads what the replay produced and changes nothing. Each checks every lesson and tour against this list,
   whose full wording is the inspectors' checklist `x-tutorial-inspect` in the tooling repository; the two change
   together:
   - **Purpose.** First the entry's title and description; then every step is judged against them, and a step that
     does not serve what the entry says it teaches is a finding.
   - **Target.** A card points at exactly the element its text names: a button, field, table column, tab, menu,
     dialog, status-bar item, sidebar group or chart. For a chart, the plot area, never its toolbar, selector or tab.
   - **Covering.** The card covers neither that element nor anything the step asks the learner to read or use.
   - **Text.** What a step says matches what the capture or output shows: values, names, states.
   - **Names and quantities (N).** Match each named chart axis, table column and value to the label shown in the App,
     notebook or command-line output. Check the axis direction, units and the selected quantity, such as F or F².
   - **Behaviour (B).** Before every App fit in a lesson or tour, open **Analysis** and select **Pattern** so the learner
     sees the fitted pattern and fit statistics. This includes fits requested in the assistant panel. Check this in
     the capture as well as in the authored route (N).
   - **Steps.** No step contradicts another, repeats one or leaves out an action the next one needs. A card never asks
     for something the tutorial already did.
   - **Interfaces.** The App, Python and CLI versions do the same steps in the same order and reach the same numbers;
     a step one interface cannot do is marked so on its page.
   - **The list.** Names follow one pattern per kind: lessons numbered "N.N.", tours without a prefix. Tags match what
     the entry teaches. No chip shows a figure a learner would take as real when it is not, such as an uncalibrated
     time.
   - **Coverage.** Every feature a learner needs is taught somewhere, saving the report as HTML, PDF and CIF included.
   - **Tours and lessons.** Tours point at a control and say where to learn more. Lessons do the task.
5. **Fixes go into the lesson record** (or the tour's texts and layout), so the app tutorial, the notebook, the CLI page
   and the docs are written again together. A product defect an inspection finds is fixed in the product or filed.
6. **At most three rounds before filing follow-ups.** After each round's fixes the replay runs again and the
   inspectors look again. The release waits for findings against its committed scope, including owner requests
   made before a task's scope freeze. File remaining findings outside that scope after the third round.
7. **A fresh consistency pass comes last**: one inspector that saw none of the rounds reads all three interfaces of
   every lesson side by side, for the same steps, numbers, names and order. Its findings get one fix round.

## Release receipt

The release guard requires the latest successful full release run of the Tests workflow at the exact
`dev` head. The run must execute the lesson notebooks with the installed candidate wheel, the CLI
lesson checks, the App fast replay and the candidate receipt check. The Linux report verifies that
the App and CLI checks pass on the test shards. The ordinary release pull request must pass its own checks.

Give the Tests workflow the versioned installer run ID for the same candidate and the full commit SHA
for the evidence. The notebook check verifies the installer artifact and wheel, runs the lessons using
the installed wheel, and keeps the result for the receipt check. To obtain hosted sources for an evidence
commit, run the checks on the same candidate with the installer input first, then supply the evidence SHA
to the release run. The evidence commit lives in the edi repository and falls outside the candidate tree.
Store a sanitized summary for each source run. Keep credentials, project data and live exchanges in
their approved storage. Give each report the full candidate SHA, its route and the evidence location a
reviewer can use.

Beside the receipt, `assistant.json` holds the live assistant runs: every example and every intake case, with Show
actions on and off, each passed by an app built from the candidate. `lesson_release.py --assistant` writes it from the
output folders of `assistant_matrix.py` and `assistant_intake.py`, with each run's own record and its log's SHA-256.

At `release-evidence/<candidate>/receipt.json`, record `schema: 1`, the full `head` and `tree`, and the
following keys under `replays`.

| Key | Entries and evidence |
| --- | --- |
| `app-1440x900`, `app-1024x700` | Each lesson and tour in the App at the named size in light theme |
| `app-connected` | Each assistant lesson with a connected provider |
| `notebook`, `cli` | Each lesson published for that interface, run through its Result checks |
| `live-claude`, `live-outside-assistant` | Each lesson, followed live through its Result checks by the named assistant route |

Inside each route, key the entries by manifest ID, such as `lesson-1.1`. Each entry has a `status` of
`pass`, a `result` naming the verified outcome, an `evidence` path to a Markdown report and a
`witness` path to a JSON record within the candidate's evidence directory. Each report includes
`Candidate: <full SHA>`, `Route: <route>`, `Result for <entry ID>: <result>`,
`Source run: <location>` and `Witness: <path>`. The live assistant reports also include
`Mode: live`. The two sized App reports include `Theme: light`.

The witness gives the candidate, tree, route, and source location and SHA-256. Its `entries` map records
the status, result, observed and expected values, and any tolerance for each named check. App witnesses
record the viewport and captured cards. Assistant witnesses record the mode and provider receipt.
The notebook witness names the same wheel-run record produced by the installed notebook run.

The lesson's execution inventory governs each entry. Record the ordered CLI step IDs in `commands_run`
and the sanitized, anchored stdout in `outputs` where the inventory expects displayed results. For a saved
result, record the verifier's exit status and its matching stdout in `saved_result_exit` and
`saved_result_output`. For an App checkpoint, `checkpoints` maps the step ID to its reported native
result lines. For a manual result, record the inventory's criterion and the observation in
`manual_result`. A live witness names its tested interface in `result_interface`.
For lesson 7.3 in the App, keep both the fit checkpoint and the output of the common verifier.
During the manual inspection, use the full Location shown for the open project as the verifier's input
and check that the verifier confirms the saved fit, the Free and Shared flags, and the measured data.

CLI and notebook evidence require a hosted Tests source. For CLI, cite the successful attempt and the
digest of the Linux shard's job log. The gate requires that shard's lesson step and each lesson's verified
completion line. For notebooks, cite the Tests attempt and its installed notebook job log, or its retained
wheel-run artifact and digest. The gate checks the candidate, producer, attempt and results. For a restricted source,
name its custodian. The inspector compares the source and its digest with the sanitized witness in the
approved storage, including the assistant provider receipt where required.

Use `inspection` to record `application`, `notebook`, `cli` and `consistency`, each with a separate
report and their `round` number. Use the same evidence fields and a route of `inspection-<key>`.
Record a clean report with `status: pass`. The JSON witness lists `release_blockers` and `unverified`.
List missing evidence and blocking findings separately while work remains. The release gate requires both lists to
be empty and the report to state `Release blockers: none` and `Unverified steps: none`.
At the round limit, document only findings outside the committed release scope with `status: filed`, an `issues`
list and one `Nonblocking follow-up: <issue>` line per issue in the report.

## Consequences

- A release takes the replay's time plus the inspection rounds. The replay of all lessons and tours runs unattended.
- Card placement and the covering check share one rule, so a card placed by the app cannot fail the check without the
  check naming what it covers.
- Lesson records carry `reads` for the controls and charts a step asks the learner to look at beyond the one it points at.
  Measuring those controls uses the current layout without scrolling to them.
- The inspectors' checklist is this ADR; a new rule for lessons is added here, not only to a brief.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| One inspector for all three interfaces | Rejected: it reads one interface well and skims the others; three in parallel take the same time. |
| Inspect only lessons changed since the last release | Rejected: a change in the app moves cards and values in lessons nobody edited. |
| Require every follow-up before release | Rejected: release blockers must close. Findings outside the committed scope become issues. |
| Rely on the mechanical checks alone | Rejected: no check can tell that a text describes the wrong thing or that a feature is never taught. |
