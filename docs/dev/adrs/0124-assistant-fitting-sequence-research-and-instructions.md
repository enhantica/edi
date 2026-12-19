# 0124. The assistant's fitting sequence, research and instructions

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** The fitting sequence, Python entry point, assistant tool, report card, shared instructions,
  model selection, research tool and ChatGPT recordings are in place. Section 5 tracks the remaining live provider work.
- **Priority:** High
- **Forward constraint (binding on new features):** a fit the assistant runs for the user goes through
  `run_fit_sequence`; a new fit kind or experiment type adds its stages to the sequence's table, never to a skill or
  to one provider's instructions. Every provider receives the one text in `data/assistant/instructions.md`.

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

For a project with a sequential scan, the tool uses the app's Fit entry to run the declared scan from its template.
The reply gives the published file counts. Scope and givens belong to staged single, joint and independent
refinements; in independent mode (ADR-0081) every stage fit runs each experiment alone with its own structures and
the pooled result is the stage's objective.

- **Stages per experiment family**, from the project's sample form, beam mode, probe and joint state:
  - powder, constant wavelength (neutron and X-ray): scale, zero and cell with the wavelength held; background;
    symmetric profile; asymmetry, then the release of an FCJ tie (below); for X-ray the Kα ratio and absorption only
    when active and anchored; ADPs; coordinates;
  - powder, time of flight: scale, offset and cell with the calibration held; background; calibration terms only when
    a given, a standard or another dataset anchors the cell, or the project holds the linear term, which then fixes
    the axis for the quadratic and reciprocal terms, lower order first; symmetric profile; asymmetric rise and
    decay; ADPs; coordinates;
  - joint, multi-bank and multi-phase powder: links and scales, seeding each shared cell against one anchored dataset
    before accepting the joint opening against the original bank sums, then
    background, calibration (time of flight only), profile, asymmetry and its release, and for X-rays the Kα ratio and absorption when
    anchored, per dataset in stable order, then shared ADPs and coordinates;
  - single crystal, constant wavelength and time of flight: scale (per dataset), extinction when present, coordinates,
    ADPs keeping the isotropic or anisotropic model; no cell, profile or background stage;
  - magnetic structures, in every family above: a final magnetic stage after the nuclear stages, fitting the magnetic
    mode amplitudes, or the independent moment components where no mode drives them (a moment a mode sets is not
    fitted itself), from a zero start too (crysta seeds an all-zero site or mode family, ADR-0109); magnetic
    form-factor coefficients (such as Co²⁺ ⟨j2⟩) stay fixed unless the project frees them. A structure without moments
    or modes has no magnetic stage. The correlation rule applies as in every stage. (Amended 2026-12-14, owner: the
    stage first fitted only moment components the project had already freed, so mode amplitudes were never fitted.)
  - the scale of a magnetic phase, in the scale stage, with no setting of its own: a structure in one magnetic space
    group that scatters both nuclearly and magnetically has its scale refined as every other; a nuclear phase with a
    separate magnetic-only phase (every scattering length 0) on the same pattern has the magnetic scale tied to the
    nuclear one, `scale_mag = scale_nuc * (V_nuc / V_mag)^2` with the two cell volumes at the start of the sequence,
    added as a sequence relation (visibly, with Show actions) and refined through the nuclear scale; crysta multiplies
    the scale by |F|² with no cell-volume term, and a structure factor summed over a cell k times larger carries k² of
    the intensity per cell. A user relation on either scale is left alone. A difference pattern, where no enabled
    linked structure gives nuclear scattering, has its scale never freed by the sequence: the user's value stays and
    the report lists it as held with the rule `scale:difference_pattern`. (Added 2026-12-19, owner: a staged fit of
    such a phase from zero moments handed back at the scale stage with the scale at 0 or below; holding a scale while
    the moments are zero was rejected for a new setting.)
  - a closing stage, last, in every family: every parameter the project frees that no stage above covers (an
    occupancy, the constant-wavelength wavelength, sample displacement and transparency, size and strain broadening,
    time-of-flight absorption and the like) is freed with everything accepted, under the same checks. A free
    parameter a rule holds is not freed and the report lists it with its rule: the wavelength without an anchor
    (`wavelength:no_anchor`: it scales the axis with the cell, so a linked phase's fixed cell or another dataset
    must anchor it), or a term whose own stage was skipped (`<stage>:<reason>`, such as `calibration:no_anchor`).
    A parameter a stage held out of range or for a correlation and the final fits did not free again is listed too
    (`physical_check:<check>`, `correlated`). There is no closing stage when nothing is left to free. (Amended
    2026-12-14, owner: such parameters were left out silently. Amended 2026-12-17: an occupancy and the wavelength
    the project frees are the user's choice and FullProf fits them; holding them by rule left the Co2SiO4 oxygen
    occupancies at their start and the displacements far from the reference.)

  Background is estimated before the first fit and held for the first stage, when the project holds none of its own (a
  line-segment background with fewer than two points, or no polynomial terms); a background the project holds is
  the user's and is fitted as it stands. A group with no eligible parameter is
  skipped and the skip is recorded. User-fixed parameters, existing relations, declared calibration and an explicit
  user subset are respected. In a joint fit a given anchor names its specific dataset and stage, such as
  `bank1.wavelength_ratio`. A single selected dataset also accepts a bare stage name. Calibration can use
  a fixed cell or another anchored dataset only through an enabled link to the same phase.
  A cell component or calibration coefficient driven by a project relation requires an explicit anchor
  if it prevents the sequence from proving the standard stays fixed. A cell seed holds the anchor bank
  calibration coefficients during its fit. When the seed would leave a relation target outside its bank scope,
  the opening joint fit starts from the project's values and retains the relation and the same acceptance checks.
  The free flags a project already carries are the user's choice of what may be fitted, so
  the stages free only those; a project with none set stages every fittable parameter of each group.
- **Iteration limit.** The project's iteration limit bounds one fit. A stage fit that reaches it while still
  lowering the objective is continued from where it stopped, at most five times, as a person pressing Fit again
  would; the stage's start stays the first pass's record. (Added 2026-12-17: the Ho2BaCuO5 WISH scale stage, 16
  parameters under a limit of 10 iterations, was handed back as not converged.)
- **Advance.** Accepted parameters stay free and the next group is added. A stage is accepted when the fit is
  adopted and converged, the objective is finite, the weighted sum of squares is no larger than the accepted one (plus
  `1e-12 × max(1, wss)`), every free value is finite, the correlation rule passes and the stage checks pass.
- **Correlation.** After each stage fit, a pair of free parameters with |r| > 0.99 undoes the stage. Pairs are sorted
  by |r|, then by parameter path; the lower-priority new member of the first pair is removed until no pair remains
  (accepted before new; a supplied anchor stays fixed; lower order before higher, so X before Y; then path). The reduced
  set is fitted once and must pass the same rules; the stage's report keeps the pair that caused the drop, after a
  physical hold too (2026-12-17). After the last stage the undone members get one fit with the whole
  model, since an early correlation often comes from a model still far from the data; they stay only if the same rules
  pass. The limit was a draft 0.95 until the comparison below: FullProf fits the BEER banks' σ₁ and σ₂ at r = −0.979,
  the D1A and lab U, V and W at −0.964 and −0.976 and lab PbSO₄'s cell a and c (−0.998 early in the sequence) with
  every term free, so the owner set 0.99 with the end retry on 2026-12-01; it changes again only with evidence from
  that comparison. A stage fit that finds no step lowering the objective leaves the values unchanged and its group free.
- **Stage checks.** Every value the stage changed, free or driven through a relation (ADR-0024), must be physical:
  scales > 0, Biso ≥ 0, a changed anisotropic tensor positive definite, occupancy in [0, 1], cell lengths > 0 with a
  positive-definite metric and scalar extinction ≥ 0. The anisotropic Larson quadratic must stay nonnegative in every
  direction and uses signed cross coefficients, with half the polynomial coefficient in each symmetric matrix entry.
  At every listed reflection the active profile must have a positive width. Gaussian Jorgensen uses positive Gaussian
  variance. Mixed Thompson-Cox-Hastings profiles use nonnegative Gaussian variance and positive combined width, which
  allows a negative Lorentzian term while the peak keeps its width. A held, unchanged value is not checked. A
  Biso below zero, an occupancy outside [0, 1], an anisotropic tensor that is no longer positive definite or a
  negative width holds that parameter (the site's tensor terms, the width's moved terms) at its accepted value, and
  the stage is fitted once more without it, recorded as `physical_check:<check>:<path>` in the stage's reason; the
  reintroduction fit frees it again (amended 2026-12-14: a tensor used to hand back, leaving the coordinates unfitted). In a
  joint fit a stage is judged by the summed weighted chi-square, which may stay the same or fall, and no dataset's
  chi-square may rise by
  more than 2 % of its value before the stage; a larger rise hands back (owner, 2026-12-02: freeing the lab asymmetry
  of the PbSO₄ D1A and lab case raises D1A by 1.46 % while the pooled value falls). Residual windows without a measured limit are recorded in the report and gate nothing.
- **Hand-back.** A strong pair between two accepted parameters, missing covariance, a failed reduced-set fit, no
  remaining subset, a failed or unavailable check, missing prerequisites or an engine refusal stop the sequence at the
  last accepted state with a typed reason.
  A stage whose hold-and-retry refit still fails, or whose fit the engine refuses, is the exception: it is undone
  (status `undone`, the failure in its reason) and the later stages run. A reintroduced parameter that fails its
  check again is held once more and the rest are refitted in the same reintroduction row, whose reason keeps the
  failed check as a stage's keeps a physical hold's. The report table names an undone trial's cause only from the
  row's record, the check its reason names or the strongest pair when the retry removed one of its members, ahead
  of the trial's stopping rule. (Amended 2026-12-14: a WISH bank's width run to NaN ended the Auto fit before
  the ADP and coordinate stages.)
- **Stop.** Every stage is completed or skipped. After the last, at most one more same-set fit tests
  `|χ²ᵣ,new − χ²ᵣ,old| ≤ 0.001 × max(1, |χ²ᵣ,old|)`. The final reintroduction and plateau fits each have their own
  `terminal_trials` row and stopping rule. The `stages` list describes the plan. A rejected plateau fit leaves
  the accepted result in place and ends at the pass limit.
- **One fit.** Whether the sequence completed or handed back, it then fits everything its stages set out to free,
  once, from the same start. When that fit converges, passes the checks and ends with a lower objective, it replaces
  the stages' result and the sequence completes with `one_fit_lower`; the report's `one_fit` row records it either
  way (the report text lists it after the stages, 2026-12-18), with its strongest pair (the stages' correlation rule shaped their own path; the plain fit reports its pair). (Amended 2026-12-14, owner: the ncaf WISH Auto fit stopped at χ²ᵣ 31.2 while one fit of the example's free
  parameters reaches 9.50. It ties atoms sharing a site as the ADP stage does, so the relation is
  kept whichever result is published.)
- **Mixed sites.** Before the ADP stage, atoms sharing a site in one phase get one shared isotropic displacement
  relation, reusing a matching one. Only the selected independent direction is freed. The peer follows as a dependent
  parameter unless explicitly fixed. A stage's `tried` list names the directions its attempts freed as parameters of
  their own: the following peer is left out until a retry makes it the independent one, and a direction a retry
  dropped stays listed, so `accepted` is always a subset of `tried`. `retry_removed` names what the retries held: a
  direction of `tried` or, for a physical check, one an earlier stage freed; a completed sequence's `held` list carries
  it unless the reintroduction fit, or the one fit adopted in its place, frees it again, and a hand-back lists no
  holds (2026-12-18). The sequence frees no occupancy itself (one the project frees goes to the
  closing stage) and a request to keep distinct ADPs wins.
- **FCJ apertures.** When the asymmetry stage holds both S/L and D/L of one Finger-Cox-Jephcoat profile and no user
  relation touches either, it refines them tied, D/L = S/L, through one relation added as the mixed-site tie is, from
  one common start: the value they share, or the one of the two that is not 0, never with D/L at 0. The profile
  depends on the two only through H + S and |H − S| (Finger, Cox and Jephcoat 1994, eq. 4), so a fit cannot tell them
  apart and freeing both gave a singular covariance. Only when that stage is accepted, one more stage,
  `asymmetry_release`, disables the tie and refines S/L alone with D/L held at the tied value; it is kept under the
  same acceptance test as every stage and, as the one fit of the plain-fit comparison, only when it lowers the
  weighted sum of squares (a freed parameter never raises it, so an unchanged objective keeps the simpler tie); else
  the tied result stays with its relation enabled. The two are never
  refined independently. A D/L the user set apart from S/L (two different values, neither 0) is the user's: it is
  left alone and the stage refines S/L alone. (Added 2026-12-19, owner; GSAS refines S/L and H/L together only with
  data to low enough angle, Larson and Von Dreele 2004, and GSAS-II keeps one (S + H)/L.)
- **Result.** One structured report: the summary (scope, stop reason, N, P, N − P, χ²ᵣ, Rp, Rwp and Rexp for powder,
  R(F²) and wR(F²) for single crystal, pooled and per dataset for joint fits), the free parameters with s.u. or the
  reason one is missing, the moment components the fitted magnetic modes set, the free parameters a rule held with
  their rules and the values they were held at, the relations, and every stage. In the report's JSON the kept value is
  `held[].value`, a cell seed the sequence passed over is marked `anchors[].skipped`, and the closing fit's strongest
  correlation is `one_fit.pair` (all three kept, 2026-12-18). The summary also gives `reduced_chi_square_start`: the
  weighted sum of squares the sequence started from over N − P with P the final parameter count, so the start and
  the end are compared on one count (the start record alone has no free parameter, which made a lower sum read as
  a higher reduced χ²); acceptance stays on the weighted sum of squares, and the value is in the report JSON and
  text only, never in the `.edi` file (2026-12-19, owner). The
  desktop panel shows it as its own card, the same for every provider; numbers come from the fit records, never from
  model text.
- **Undo.** One Undo returns the project to its state before the sequence, whichever stage's fit the published result
  came from: on publication every parameter and extracted intensity row the sequence moved takes its live value as
  its start, one it left alone carries none, and rows a Le Bail or Pawley sequence replaced come back whole, without
  the starts a fit before the sequence had left on them (ADR-0114; 2026-12-18).
- **Effect on the project.** A completed sequence or a hand-back publishes the last accepted state as one Undo step.
  The values, relations, pooled fit record, dataset and phase shares, and computed curves belong to that same fit.
  A dataset outside the accepted fit has no share. A cancellation, an early refusal or an error restores the project
  as it was before.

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
