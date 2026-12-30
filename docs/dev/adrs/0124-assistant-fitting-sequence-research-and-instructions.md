# 0124. The assistant's fitting sequence, research and instructions

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** The fitting sequence, Python entry point, assistant tool, report card, shared instructions,
  model selection, research tool and ChatGPT recordings are in place. Section 5 tracks the remaining live provider work.
- **Priority:** High
- **Forward constraint (binding on new features):** a fit the assistant runs for the user goes through
  `run_fit_sequence`; a new fit kind or experiment type adds its stages to the sequence's table (ADR-0171), never to a
  skill or to one provider's instructions. Every provider receives the one text in `data/assistant/instructions.md`.

## Context

The same request, given to the assistant through ChatGPT, Claude and GitHub Copilot, gave different fits of the same
LBCO pattern. One found the X/Y correlation, undid the step and fitted a subset of the profile; one stopped at
reduced χ² 1.19; one gave a cell parameter of 3.88037 Å against 3.89079 Å and no reduced χ². With Copilot's "Auto" model
the assistant left the Lorentzian Y untried at a negative start; with GPT-6.2 Sol it tried both Lorentzian terms and
rejected them for non-physical low-angle widths. Each difference was a choice the instructions left to the model.

The instructions also reached each provider differently: Codex as developer instructions beside its own base prompt,
Claude appended to Claude Code's system prompt, Copilot through an `AGENTS.md` file behind Copilot's own prompt.
Claude's and Copilot's web tools were off (ADR-0108 §6), so their research was narrowed to what the weakest provider
could do.

This extends ADR-0055 (controller and tools), ADR-0058 (product skills) and ADR-0108 (providers and accounts).

## Decision

### 1. The standard fit is code

`edi::run_fit_sequence` runs the standard fitting sequence for every supported experiment type. The assistant calls it
as one tool, `run_fit_sequence`, and Python calls the same function as `Project.fit_sequence()`. The model picks no
stage, group, threshold, undo or stop; it reads the request, asks for missing facts with question cards, explains the
result and explains a hand-back. `run_fit` and `undo_fit` remain for an explicit user request outside the standard
sequence.

For a project with a scan, the tool uses the app's Fit entry to run the declared scan from its template, in the mode the
project has: Sequential, Independent or Joint. The button and the tool share one rule for
when a fit would save too many pattern files (ADR-0145), and answer it differently. The button asks first whether earlier
results may be replaced, then whether to save the files, to fit without saving them, or to cancel. The tool checks the
size first: above the limit it does not start the fit, and its reply tells the user to press Fit and choose there, or to
clear Save patterns. Below it, the user is asked before earlier results are replaced. Linked data that must be downloaded
first are counted after the download, by both.
The reply gives the published file counts. Scope and givens belong to staged single, joint and independent
refinements; in independent mode (ADR-0081) every stage fit runs each experiment alone with its own structures and
the pooled result is the stage's objective. The start and every iteration the sequence reports are pooled the same way,
an experiment not fitted yet standing at its start, a finished one at its final values and one with nothing free in the
stage at its present ones, so the status bar and the acceptance of a stage compare the same experiments on both sides.
Pooled means the sum of the weighted residuals over the sum of the degrees of freedom; an experiment that fits exactly
keeps its degrees of freedom in the sum. The pooled Rwp divides by the sum of every experiment's w·yobs², an exact one's
included. An experiment with nothing free is calculated at its present values, with its own background points even when
an estimate is due; it is never fitted to be measured.

What it fits, in which order, what it keeps, holds and gives up, and how it ends are the rules of
[ADR-0171](0171-auto-fit.md). The numbers behind them, what was dropped and the results of the shipped examples are in its
[annex](annex/0171.md). This section keeps what the assistant and the app show of a run, and how its result reaches the
project. Source comments that name this ADR for a stage, a limit or a held value mean ADR-0171.

- **A parameter a tie sets** (mixed sites, FCJ, moments) reads in the Analysis table as one a user's constraint sets:
  its Free box is clear and disabled, with the constraint as the reason. Adopting the sequence's result refreshes the
  fit marks of [ADR-0053](0053-what-a-fit-can-free.md). Disabling the tie or Undo gives the box back. (2026-12-20.)
- **Undetermined s.u.** A free parameter that loads on a direction crysta's covariance dropped has an undetermined
  s.u., never a small number: the fit result counts those directions in `rank_deficiency` and names the parameters
  in `undetermined_columns`. The app shows the warning icon alone in the s.u.'s place, the reason on
  hover; the report and the command line write "undetermined", and Python's `uncertainty_state`
  says "unknown". An s.u. of exactly 0 that the solver gives
  for a parameter it varied counts as undetermined too, so such a parameter is never determined under the owner's
  |value| ≥ 2 s.u. rule (owner records 2026-12-20 17:45 and 19:30). It becomes unknown once, where the fit ends, and the
  uncertainty itself carries that from there on (ADR-0152). What the fit varied is the list of ADR-0152, the only source:
  `Parameter.fitted` in Python answers from it. A project a development build saved with a `fitted` column in
  `_fit_parameter` opens as one without the list, and nothing is read from the column. A stage shown on the page brings
  the list of its own fit for the marks, with its uncertainties; Stop and the Undo of a shown fit put both back.
  A scan's dataset reads its own results row (ADR-0026).
- **Result.** One structured report: the summary (scope, stop reason, N, P, N − P, χ²ᵣ, Rp, Rwp and Rexp for powder,
  R(F²) and wR(F²) for single crystal, pooled and per dataset for joint fits), the free parameters with s.u. or the
  reason one is missing, the moment components the fitted magnetic modes set, the free parameters a rule held with
  their rules and the values they were held at, the relations, and every stage. In the report's JSON the kept value is
  `held[].value`, a cell seed the sequence passed over is marked `anchors[].skipped`, and the closing fit's strongest
  correlation is `one_fit.pair` (all three kept, 2026-12-18). The summary also gives `reduced_chi_square_start`: the
  weighted sum of squares the sequence started from over N − P with P the final parameter count, so the start and
  the end are compared on one count (the start record alone has no free parameter, which made a lower sum read as
  a higher reduced χ²); acceptance stays on the weighted sum of squares, and the value is in the report JSON and
  text only, never in the `.edi` file (2026-12-19, owner). The sequence's start, and each stage's, is computed before
  any relation is added, so a tie that moves a value does not change the reported start (2026-12-20). With several
  datasets the report says how they were fitted, `fitting_mode` (single, joint or independent) in the JSON and a line
  in the text and the closing table, since a pooled χ² alone reads as one shared fit (2026-12-22). The
  A run whose stages ran but kept nothing is a hand-back, never a refusal: its reason is the last undone stage's when
  that is a hand-back reason (`missing_covariance`, …), else `no_remaining_subset`; refused is for a run with nothing
  to fit. Such a run reports the last fit's agreement as a trial, `trial` in the JSON with the datasets it covered and
  "Last trial, not kept" in the text and the chat, which name those datasets whenever the run had more than one, with
  each dataset's own factors when the trial fitted more than one (`trial.banks`); the project keeps its own values
  (2026-12-20). The
  desktop panel shows it as its own card, the same for every provider; numbers come from the fit records, never from
  model text.
- **Undo.** One Undo returns the project to its state before the sequence, whichever stage's fit the published result
  came from: on publication every parameter and extracted intensity row the sequence moved takes its live value as
  its start, one it left alone carries none, and rows a Le Bail or Pawley sequence replaced come back whole, without
  the starts a fit before the sequence had left on them (ADR-0114; 2026-12-18).
- **Effect on the project.** A completed sequence or a hand-back publishes the last accepted state as one Undo step.
  The values, relations, pooled fit record, dataset and phase shares, and computed curves belong to that same fit;
  the record's iterations are the whole sequence's, retries included, and so is its fitting time: from choosing the
  scope, estimating a missing background and planning the stages until the project holds the result, without a caller's
  own work between two stages. While it runs, the free and fixed counts are the current stage fit's, with the
  background terms and relations the sequence added to its copy.
  A dataset outside the accepted fit has no share. A cancellation, an early refusal or an error restores the project
  as it was before. The fit's result files are written only after the sequence is adopted, and follow the published
  fit, so a later save writes them: a trial, a hand-back with nothing kept or a Stop leaves the files of the earlier
  fit as they were (2026-12-20).
- **Shown on screen.** With Show actions on, the desktop plays the sequence as a user would run it. (Added 2026-12-20.)
  - Every fit starts with the pointer moving to Fit and clicking it: each stage's, a retry, a continuation after the
    iteration limit, a dataset's own cell fit, the reintroduction, the plateau and the one fit of everything. A
    series is fitted by the same click, and so is an ordinary `run_fit`; from a page with no Fit button, such as Home,
    the Analysis page is opened first. A Fit button that cannot be clicked refuses the fit; it is never started
    without the click.
  - Before each click the Free boxes, the relations and the values are exactly what that fit starts from, the stages
    kept before it included; a relation a stage adds is on the project first.
  - A value a fit holds, when it differs from the one on screen, is set in its field by the shown step, after the boxes and
    before Fit is clicked: the step the app shows for every value the assistant changes, with the field opened and the
    pointer on it, and no key strokes. The field shows the new number before it closes; if it does not within the limit of
    every shown step, the Auto fit ends there and no Fit follows, unless the user closed it. A fit that costs too much beside
    the one before it goes back by one Undo to the result of that one, and a value the next fit holds is again set by its
    own step, never by the Undo, also when it is the project's first value (2026-12-28). All values one fit holds are one
    edit, made in the first of their fields, so the project never holds a part of them; the pointer then opens the others,
    each showing its new number. That fit decides about them, so no calculation takes one back before it (2026-12-30).
  - A fit's values and pattern are shown when it ends. When the sequence does not keep them (a physical check, a
    strong correlation, χ² no lower) and the next fit starts from the kept values, the pointer clicks Undo and they
    are back; only then are the boxes or the relations changed and Fit clicked again. Trial values that stay need no
    Undo: the visible clicks are then those on the boxes, the relations and Fit (2026-12-28). A restart from the
    project's own values, as the second fit of everything is, is a visible going back: an Undo click of its own, one
    for each Fit however many steps come before it. After
    a trial that was not kept that one Undo goes straight to those values with the kept boxes, so one rejection whose
    values go back is always one Undo, also when the trial ended where it began. The Undo takes back values; it puts
    back the sequence's relations only when no independent value differs. The boxes stay as the trial had them, so
    changing them is always the visible re-selection. A stage undone for the relation it added alone goes back the same
    way. Undo takes back the sequence's own values only: a value the user changed stays.
  - When the one fit of everything is undone and it had other boxes or relations than the kept ones, the kept boxes
    are ticked and Fit is clicked once more, from the kept values; its result is the one adopted, and its `refit` row
    is in `terminal_trials`. If this fit is undone too, the kept values stand. "Other" is judged from what the project
    shows before each Fit, never from the boxes asked for: the free independent boxes in the fitted datasets and the
    enabled relations with their definitions. It is judged after the Undo, against what the refit fits. The sequence and
    the desktop take that Undo from one function (`sequence_undo`), so both see the same project after it. With nothing
    other, the run ends on the Undo and keeps the last accepted result; the `refit` row is listed as `skipped`,
    `same_selection`, and the report and the chat say that nothing else could be tried (decision record
    2026-12-21 02:50). A sequence run without the screen ends the same way, so both keep the same result.
  - The last trials of held parameters (the earlier sequence in the annex to ADR-0171) are shown as the one fit is: an
    undone one goes back by one Undo click, and the kept boxes are fitted once more by a Fit click. With free Pawley
    intensities that fit is left out and the run ends on the Undo.
  - The Analysis table keeps its filters through every step: they change only when the pointer chooses a category to
    reach a box. A fit's other Free boxes can then be outside the category shown.
  - The boxes, the relation buttons, Undo and Fit are the real controls: the pointer's click is the one that acts. A
    control that cannot be clicked ends the sequence; the change is never made without it.
  - Undo, after an ordinary fit that failed as well, is never done without its click. When it cannot be clicked the
    rejected trial stays on the project and the answer says so; `undo_fit` clicks it later. Stop, a disconnect and the
    end of the turn still take the trial back at once. An Auto fit ends there, and what it left is one Undo step, back to
    the project before it; once it has ended, only that Undo takes it back (2026-12-28). The answer names `undo_fit` only
    when that step is there: after an edit made meanwhile it is not.
  - A fit that is neither the stage's result nor rejected, a dataset's cell fit, is shown as any other.
  - The status bar, the chat's steps and the closing table show a stage by its number in this fit and what it adds, in
    the app's own words, such as "Stage 1: Scale, cell, 2θ offset" (the owner, 2026-12-21). The words come from one table
    in the app, by the parameters added, so each kind of experiment names its own; what a relation sets is left out, and
    more than four terms of one group are named by the group. The closing fits are "All kept parameters", "All
    parameters at once" and "All kept parameters, again". Every click of a stage has that name, and a chat step and a
    table row of its own: a retry adds what it holds, "· retry, X held", a dataset's cell fit "· cell first", and a
    closing fit of less than its name says what it frees. The status bar shortens only what follows the name. The stage
    names in this document and in the report's fields stay as they are.
  - The status bar names the stage, which of its fits it is and, with several datasets, the one it fits by name or how
    many of them it fits jointly, and then the result. Datasets fitted one by one are only those with something to vary. A fit of other datasets than the one on screen first brings one of them on screen.
  - A result whose pattern cannot be calculated, such as a negative peak width, is shown by its values alone and is
    undone the same way.
  - A background the sequence estimated is on the project, its boxes clear, before the first click. It leaves with a
    sequence that is not adopted, unless the user has edited it.
  - A stage's caption, and a closing fit's, gives χ² before and after when the stage is kept, and the kept and the trial χ² when it is not.
  - A shown value belongs to the sequence only until the user changes it. An edit is never written over, by a later
    stage or by the ending: the sequence closes unpublished, the edit stays and every other value goes back. While a stage
    calculates, and from a value set for the next fit until that fit starts, the edit is refused instead and the sequence
    goes on, as the project may be one no pattern can be calculated for (2026-12-30).
  - Stop takes effect wherever it is pressed, also after a stage's fit has ended and its result is being prepared:
    no further fit runs, nothing is published and the starting values return, with the Free boxes and the project's own
    relations as they were, after an Undo of the sequence's too.
  - A sequence whose selected experiments hold no measured data yet is refused before any download or box.
- After the steps, shown or not, the chat closes with tables edi writes from the report: the stages that fitted
  something and the closing fits (how many parameters were kept, χ² before → after, Rwp, outcome), the agreement
  factors, and what was held and why, under the Analysis table's names. They look like the tables of a reply. They end
  with a link that opens the Report page, whose tables have the fitted values; the chat does not list those. The link
  is there only while the project's result is that fit's own, by an id its adoption writes into `_fit_result.message`,
  which a save keeps: not after a stopped or refused fit, nor once another fit replaced the result. A conversation saved
  by an earlier version, with the report as plain text or with the values and a link in its tables, shows the same
  tables without them; a plain text has one row for each stage, since it does not say which clicks there were. The
  assistant's own text does not list the tables again.

### 2. Research

Every provider has the edi tool `research` (search and fetch) over a versioned catalogue: the EasyDiffraction guides and
physics pages, edi's documentation at the build's commit, and approved papers starting with McCusker et al. (1999) and
Toby (2006). It fetches only by HTTPS GET from an exact catalogued origin and path, rechecks every redirect, refuses IP
literals and private addresses, and returns at most 8 KiB of text from at most 1 MiB, within 10 s. The instructions name
it as the first place to look. The catalogue is `data/assistant/research/catalog.json`: the physics reference and edi's user guide are bundled at build time and served from this build, with the build's commit as their revision, so they need no network; a paper is catalogued with its citation, DOI and a summary, and its full text is read only when the catalogue names an open page for it. The desktop transport resolves the catalogued host within the request deadline and rejects any private address. It connects directly to a checked address and verifies TLS for the catalogued hostname. DNS, connection attempts and transfer share the remaining deadline. Each provider's own web reading is on: Claude's WebSearch and WebFetch, Copilot's
`web_fetch` (GitHub's `web_search` once a signed-in session shows the name it is offered under), ChatGPT's hosted search. File, command and agent tools stay off. ADR-0108 §6 is
amended to match.

### 3. One instruction text

`data/assistant/instructions.md` is the one text every provider receives, embedded at build time with this build's
commit filled in. Codex takes it as `baseInstructions` on `thread/start` and `thread/resume`, which replace its own base
prompt; the bundled skill bodies follow as developer instructions. Claude reads the same text, skill bodies included,
through `--system-prompt-file`, which replaces Claude Code's prompt. Copilot still reads it from `AGENTS.md`; the headless
`session.create` with `systemMessage` in `replace` mode becomes Copilot's route once a signed-in trial shows it keeps
identity, cancellation, effort, edi's tools, history and the tool denials, and becomes required if that trial shows
Copilot does not read `AGENTS.md`. Claude and Copilot receive the same text with edi's tool names spelled as they call them. The text carries a check phrase so a live session can show which text it received.

The text states the peak-profile rules every model follows whether or not a skill is loaded: try both Lorentzian terms,
judge a profile change by the total width over the measured range, and undo and refit the lower-order term when two
profile terms correlate above 0.99.

### 4. A default model per provider

`data/assistant/model-defaults.json` names the model and effort each provider's composer opens on when nothing is
saved, matched by id or by the name the catalogue lists. It is used only when the account's catalogue offers it; "Auto"
and every other listed model stay selectable. The first defaults are GPT-6-Luna at medium for ChatGPT and GPT-6.2 Sol at
medium for Copilot; Claude has none until compared. A comparison of two or three models per provider on the LBCO fit
confirms or replaces them.

A choice is saved for its account and provider. A fresh sign-in opens on the available provider default.
A completed catalogue that lacks this account's own saved choice shows "The saved model is unavailable".
Incremental catalogue updates keep an available selection.

### 5. Comparison across providers

Each experiment type has a committed comparison case. Offline replays check that a recorded case calls
`run_fit_sequence` with the same inputs as a direct fit, runs the same stages and agrees numerically within
`|a − b| ≤ 1e-10 + 1e-8 × max(|a|, |b|)`. The same comparison applies when adding another provider's recordings. The sequence also
is compared with FullProf or published values on matched models, with χ²ᵣ recomputed from the reference's own
profiles or reflection lists; a quantity without such a reference is a labelled regression pin.

Before each release the assistant also runs on every example in both Show actions modes:
`tools/assistant_matrix.py` starts the desktop app headless for each example and mode (`edi_app_assistant_matrix`),
asks the signed-in ChatGPT account (GPT-6.2 Sol at medium effort) to fit it, and checks each run: it ended without an
error or a refused call, the standard fit's numbers meet the example's references, the tool calls follow the
instructions, a judge (the same model at high effort) reads the transcript, and both modes reach the same result. It
writes a summary table and the logs; CI replays the recorded exchanges only.
With Show actions on, the matrix plays the same pointer moves and clicks at a fifth of the pace a person sees
(`--pace`, `EDI_TEST_ASSISTANT_ACTION_PACE`): every pause of a click and the pointer's drawn moves scale, the
steps and their limits stay (owner, 2026-12-22).
For a fit admitted below the FullProf interval, the summary retains the objective and interval, the observation
counts and free counts, each bank's included mask and weight on both sides, and each fitted value with its
reference and absolute limit or reference question. The mask digest is SHA-256 over the sorted included
coordinates encoded as big-endian binary64 values.
The runner records the checkout's project file hashes before launch. The desktop checks its private copy against
those hashes before opening it, and the runner admits its result when the copy and the checked inputs agree.

Capture uses ChatGPT GPT-6.2 Sol at medium effort through the bundled Codex 0.172.0 runtime
(owner, 2026-12-02). `tools/assistant_matrix.py --capture --approve` runs the seven comparison cases with
Show actions off and writes each normalized exchange to
`tests/fixtures/assistant_sequence/<case>/chatgpt.json`: model and effort; `edi_revision`, the edi commit the app
was built from; `crysta_revision`, edi's crysta SDK pin; the runtime pin; the instruction digest; `fixture_digest`,
SHA-256 of the compact, key-sorted JSON that maps each tracked project file's relative path to its SHA-256 (a scan's
`analysis/results*.csv` is an output and left out); `sequence_version`, the N of the report's
`edi.fit-sequence-report/N`; the tool calls without per-run call ids, the model's free-text `purpose`, or a scope
naming every experiment of the case; and the report.

The capture driver selects the requested model and effort from the signed-in catalogue before submitting the prompt.
It checks the model and effort observed by the adapter, the app's embedded revision and rendered instruction digest,
the runtime executable's version and SHA-256, the submitted prompt, and the completed assistant message and native
terminal event. It replaces the recordings only after the requested run set passes the capture checks.

#### Future extensions

Claude is not yet captured, and GitHub Copilot is not yet captured. Offline adapter checks exercise the fitting
tool and verify the report card for both providers. To add live recordings, extend the matrix runner to select
each provider, sign in on the capture machine and run the same cases with Show actions off. Write normalized
`claude.json` and `copilot.json` files beside `chatgpt.json` and add them to the offline replay.

Copilot runs conversations over ACP today. A signed-in trial must check the instruction marker over ACP and over
the proposed headless system-message route, and verify that the latter preserves identity, cancellation, effort,
edi tools, history and tool denials before switching. In signed-in sessions, confirm Claude offers WebSearch and
WebFetch, and identify Copilot's GitHub web search tool before allowing it. Check those sessions still deny file,
command and agent tools. Use the same LBCO fit to compare listed models and record the results before revising
the defaults.

### 6. What remains of earlier assistant plans

The read surface (`inspect_project`, `inspect_data`) and the sequence report cover the planned state snapshot and
structured diagnostics. Each hand-back names a suggested action. A separate residual-only preview is not built: an
undoable sequence trial serves that purpose. The per-type sequences are the strategy presets. FullProf conversion cases
enter through the comparison cases; a GSAS-II full CIF acceptance case is left for later.

## Consequences

- The same project, scope and constraints reach the same fitting code through every provider.
- The skills shrink to language and explanation; a fitting rule changes in one table, with tests.
- Replacing Claude Code's and Codex's own prompts removes their general guidance; anything edi needs from it has to be
  in edi's text or in the tool descriptions.
- The default models are a judgement until the comparison runs; they never hide another model from the user.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Stricter skill text only | Rejected: models still choose when to load a skill and how to read it; the four runs above followed the same skill. |
| Turning research off for every provider to match the weakest | Rejected: it narrows two providers to the limits of one. |
| Keeping Copilot's ACP route with `AGENTS.md` as final | Deferred to the signed-in trial; the headless route replaces Copilot's own prompt. |
| A global Codex config file for the instructions | Rejected: the per-thread field binds the text to the thread edi starts. |
