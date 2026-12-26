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
the pooled result is the stage's objective. The start and every iteration the sequence reports are pooled the same way,
an experiment not fitted yet standing at its start, a finished one at its final values and one with nothing free in the
stage at its present ones, so the status bar and the acceptance of a stage compare the same experiments on both sides.
Pooled means the sum of the weighted residuals over the sum of the degrees of freedom; an experiment that fits exactly
keeps its degrees of freedom in the sum. The pooled Rwp divides by the sum of every experiment's w·yobs², an exact one's
included. An experiment with nothing free is calculated at its present values, with its own background points even when
an estimate is due; it is never fitted to be measured.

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
    fitted itself), from a zero start too (crysta seeds an all-zero site or mode family); magnetic
    form-factor coefficients (such as Co²⁺ ⟨j2⟩) stay fixed unless the project frees them. A structure without moments
    or modes has no magnetic stage. The correlation rule applies as in every stage. (Amended 2026-12-14, owner: the
    stage first fitted only moment components the project had already freed, so mode amplitudes were never fitted.)
  - the scale of a magnetic phase, in the scale stage, with no setting of its own: a structure in one magnetic space
    group that scatters both nuclearly and magnetically has its scale refined as every other; a nuclear phase with a
    separate magnetic-only phase (every scattering length 0) on the same pattern has the magnetic scale tied to the
    nuclear one, `scale_mag = scale_nuc * (V_nuc / V_mag)^2` with the two cell volumes at the start of the sequence,
    added as a sequence relation (visibly, with Show actions) and refined through the nuclear scale; crysta multiplies
    the scale by |F|² with no cell-volume term, and a structure factor summed over a cell k times larger carries k² of
    the intensity per cell. The magnetic scale follows a nuclear scale that is held (fixed by the request, or left out
    of its subset) too, with nothing of the two refined; it is never freed alone (2026-12-20). When that relation is all
    the sequence has to do, it is kept with no fit, and the report says `relation_only`. A user relation on
    either scale is left alone. A difference pattern, where no enabled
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
  the stages free only those; a project with none set stages every fittable parameter of each group, with two rules:
  - **A loaded instrument file is not fitted** (owner, 2026-12-25). In an experiment with one, every parameter of the
    instrument keeps its value, whether the file states it or not: the profile's widths, mixing and asymmetry, the peak
    correction, the wavelengths and their ratio, and the d-to-TOF terms, in a joint fit for each experiment on its own.
    That holds without a size or strain model too, and when the user holds the model's terms. The zero offset, of 2θ or
    of the time of flight, is fitted, as it belongs to each measurement. A sample displacement is fitted only when the
    project frees it, as in every project.
  - **The models the project has chosen are fitted.** The terms of a size or strain model beside a loaded instrument file
    are fitted in the closing stage: the file gives the instrument's width, the model the sample's. Without a file the
    profile is fitted and the model's terms stay as they are, since both describe the same width. The terms of a chosen
    surface roughness model are always fitted there. No model is switched on: when an experiment has a file and no size
    or strain model, nothing fits its peak widths, and the report's `hints` and a message in the app say so and name the
    model as the way.

  The rule is about what is fitted, not about the lowest χ². The rough CeO₂ sample with its own instrument file ended at
  reduced χ² 7.98 without it and at 2.54 with it. Where the peaks are narrower than the file says, the fit ends higher
  than with the widths fitted; a project that frees them is followed.
- **Iterations.** The fits of a stage, its cell seeds and retries included, may take 100 iterations together, or the
  project's own limit when that is larger: the limit can raise the budget, never cut it. The reintroduction, the plateau, the
  one fit and the refit each count as a stage. A stage of more than 20 is marked as an anomaly in the report and
  the sequence goes on. One that uses them all without meeting a stop rule ends the sequence at the last accepted stage, as
  `handed_back` with `not_converged:<rule>`; no other fit follows, whichever stage it was. A stage fit that ends above the chi-square it started from, finished or not, is rejected as `objective_rose` instead: an unfinished fit that has already gone worse is undone, not handed back, and the later stages run. Datasets fitted one by one have the
  budget and the anomaly each, so a quick one does not hide a slow one: each fit gives each dataset what that dataset has
  left, never the least that any of them has. Only the ends crysta reports are told apart: a stop
  rule met, no accepted step, the limit. It detects neither a diverging fit nor a singular matrix. The report gives every
  stage's iterations, all its fits together, and under `fits` every single fit in the order it ran: its stage and kind, why it
  was not kept, what was held, its chi-square, Rwp and iterations, the dataset a cell fit fitted and `stage_index`, the
  place of its row in the run. A fit the engine refused still has its row, with no iterations. (2026-12-20, owner. The five
  continuations of 2026-12-17 are gone. Over 60 fits of the examples the median was 8 to 11 iterations and 16 took more than 20.)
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
  that comparison. A pair of two accepted parameters does not count while the fit ends at one limit of the model that
  depends on both, such as a Gaussian width near zero, which depends on U, V and W. The engine gives the correlations
  with that limit held, so the limit itself correlates the two, even where the data tell them apart. In the CeO₂ round
  robin the step that adds a Lorentzian term ends at such a limit with r(U, V) = −0.998; without the limit held, r is
  −0.848 at the same values. The rule undid that step, and the sequence ended at reduced χ² 4.64 instead of 3.60 (the
  standard alone at 5.36 instead of 4.65). The first fit that ends away from the limit judges the pair again; until then
  it is not judged. A pair with a newly freed parameter, or one that no single limit covers, counts as before, except in
  a fit that started at the limit: when no parameter the limit depends on moved by more than a tenth of its s.u., two of
  them freed together both stay. Three s.u. would also take a fit that came to the limit from far away, whose s.u. are
  large. A project already fitted to such a limit starts there, and holding one of the two only took the fit back to the
  same limit with the same correlation, so Auto fit after a fit of the CeO₂ round robin stopped at the profile stage. A
  limit that names something the fit did not vary makes the check unavailable, with that name in the reason. A stage fit
  that finds no step lowering the objective leaves the values unchanged and its group free.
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
- **Stage checks.** Every value the stage changed, free or driven through a relation (ADR-0024), must be physical:
  scales > 0, Biso ≥ 0, a changed anisotropic tensor positive definite, occupancy in [0, 1], cell lengths > 0 with a
  positive-definite metric and scalar extinction ≥ 0. The anisotropic Larson quadratic must stay nonnegative in every
  direction and uses signed cross coefficients, with half the polynomial coefficient in each symmetric matrix entry.
  At every listed reflection the active profile must have a positive width. Gaussian Jorgensen uses positive Gaussian
  variance. Mixed Thompson-Cox-Hastings profiles use nonnegative Gaussian variance and positive combined width, which
  allowed a negative Lorentzian term while the peak keeps its width until 2026-12-20 (see *Determined parameters*). A held, unchanged value is not checked. A
  Biso below zero, an occupancy outside [0, 1], an anisotropic tensor that is no longer positive definite or a
  negative width holds that parameter (the site's tensor terms, the width's moved terms) at its accepted value, and
  the stage is fitted once more without it, recorded as `physical_check:<check>:<path>` in the stage's reason; the
  reintroduction fit frees it again (amended 2026-12-14: a tensor used to hand back, leaving the coordinates unfitted). In a
  joint fit a stage is judged by the summed weighted chi-square, which may stay the same or fall, and no dataset's
  chi-square may rise by more than 2 % of its value before the step, in the closing fits too (decision record
  2026-12-21 09:20); a larger rise in a stage hands back (owner, 2026-12-02: freeing the lab asymmetry
  of the PbSO₄ D1A and lab case raises D1A by 1.46 % while the pooled value falls). Residual windows without a measured limit are recorded in the report and gate nothing.
- **Determined parameters.** (2026-12-20, owner.) The fit keeps only what the data determine, shown or not:
  - The optional shape terms are released one at a time, each in a stage of its own after the Gaussian width: the
    Lorentzian ones first, then mixing, then the rise, decay and asymmetry terms, lower orders first. A tied FCJ pair is one
    term. A phase's size and strain terms, freed by the project or by the rule for chosen models, follow the
    closing stage the same way; the coefficients of
    one directional model are one term. One is kept only when it lowers the objective; one that cannot be kept never ends the sequence.
  - Every released parameter, of any kind, is kept only when |value| ≥ 2 s.u. Every fit asks this of all it varied, the
    parameters kept before it included, so none stays free that the last fit no longer determines (decision record
    2026-12-21 09:20). Only a parameter that the F-test at the end has kept is not asked again.
  - One function, `admission`, decides whether a fit may replace the kept result, and nothing else can: a stage, a retry,
    the reintroduction, the plateau, the late optional trial, the one fit and the refit after it all go through it. It
    asks that the fit finished, that no Lorentzian term is negative and every physical check passes, that everything it
    varied is determined, that no dataset's χ² rose by more than 2 %, and that the objective did not rise, or fell where
    the fit is an optional term, the release of a tie or the one fit. What a refusal names is held and the rest is
    fitted again.
  - A fit that varies Pawley intensities can end a little above its start; the cause is open. An ordinary Fit does so
    too: the fitted PbSO₄ laboratory X-ray project ends 0.2 % higher. Such a fit counts as risen only when it ends more
    than 2 % above the lowest sum the sequence has kept so far, its start included, so that small rises do not add up.
    Datasets fitted one by one each have a lowest sum of their own. When no stage was kept and the one fit ends above
    the start within that limit, the reason is `one_fit_kept`. (2026-12-26.)
  - A refit with a term held as undetermined ends above the kept sum by what that term was worth. While the rise is no more
    than 4 times the reduced χ² for each term held as undetermined at another value than the kept result had, the same
    F-test as at the end, the fit is as good without them and the stage is kept. Here too the rise counts from the lowest sum
    kept so far. For a term a rule holds, such as a negative Lorentzian one at zero, there is no such allowance: while another
    new term of its stage is free the stage is undone for any rise, and with all of them held only the end against the start
    bounds the refit. (2026-12-26.)
  - Datasets fitted one by one are judged over the ones the new result changes. That includes one with no fit of its own
    this time, whose term was held at another value or which the one fit puts back at its start: its sum of squares is
    calculated without fitting. A dataset nothing changed is not asked for.
  - A value put back in an automatic background makes that background the recorded one, as Undo does (ADR-0040). A dataset
    measured without a fit is measured on its background as it stands, never on a new estimate.
  - An undetermined parameter is held at zero where zero is neutral (a width, mixing or asymmetry term, a moment component or
    mode amplitude, a strain-model coefficient), else at its value before the stage that released it, and the rest is
    fitted again. Where that refit of a stage ends above the kept objective with a term an earlier stage kept put back,
    the stage is tried once more with such terms held at their kept values, judged by the same checks (CeCoAl on
    POLARIS with the Chebyshev background, 2026-12-24: put back, background 12 made the width's refit rise and the width
    was given up). Once such a second try is kept, every later fit that holds the term again holds it at its kept value
    at once. The value never comes from the fit that found it undetermined. A term that does not
    lower the objective (`not_lower`) is held at the project's value, not at zero: the pattern already had what it gives
    (CeO₂ round robin: S/L at 0 took χ² from 5.51 to 12.38). That holds for a term its stage started at zero too: in the
    ferrite and austenite pair a fitted γ₀ of 4.99, held at 0, took χ² from 13.84 to 15.26. A tensor diagonal held at
    the zero it started from, with both its off-diagonal terms held at zero too, leaves the atom no displacement along
    that axis, and the tensor check judges the other axes (taurine's S1 starts from a zero tensor, and its adp_33 is
    determined while adp_22 is not).
  - Undetermined means that the data do not tell the parameter from zero, so the 2 s.u. test stands for a question a
    fit can answer: how much worse is the fit without it? After the last closing fit of a run that ends completed, each
    parameter still held as `undetermined` is freed once more, alone, with everything kept free. When the sum of squares
    falls by more than 4 times the reduced χ² of the fit with it, the F-test for one parameter, it is determined and
    stays fitted, with the value and the s.u. of that fit. A value held away from zero can fail the first test and pass
    this one: Biso 0.085(56) held at 0.5. When the freed parameter leaves a kept one undetermined, that one is held in
    its place, if the sum still falls by as much. Datasets fitted one by one are each judged by their own sum. A negative
    width stays at zero, a value a check refuses stays held, and so does one that ends in a pair with |r| > 0.99. What an
    undone stage added is not tried. (2026-12-26.)
  - With more than two such parameters one fit with all of them free comes first. It is kept when it lowers the sum by
    more than the same 4 and leaves each of them determined by its s.u. Otherwise its fall is the most that any of them
    can bring: they are tried alone, first those it moved by 2 s.u. or more, until no more than 4 times the reduced χ² is
    left to gain. A fit of all that is refused, does not end or rises sets no such limit, and each is tried. (2026-12-26.)
  - The fit of all also says which of them are worth a fit alone. With *d* how far they moved from where they were held and
    *P* the inverse of their block of the covariance matrix, parameter *j* alone should gain (*Pd*)ⱼ² / *P*ⱼⱼ times the
    reduced χ². The largest is tried first; once one is kept, the others count by what they add to it. None below 1 is
    tried: a limit under 4, as the estimate holds only near the minimum. A parameter stays free only by the F-test of its
    own fit. Without a usable covariance matrix all are tried in the order above. (2026-12-26.)
  - Each of these fits is a `reintroduction` row after the one fit and its refit, with `gain`: how far it lowered the sum
    of squares, in units of its reduced χ². It says why a value below 2 s.u. is fitted. When the last of them is undone,
    a `refit` of the kept parameters follows, as after a one fit that was not kept. It holds nothing: what the F-test kept
    is not judged by its s.u. again, here or in a later trial. If it ends higher it is undone too. With free Pawley intensities
    a repeated fit rises a little, so there the refit is skipped and the report says that nothing else could be tried. (2026-12-26.)
  - Of two undetermined parameters that only their correlation leaves so, the less determined is held: with it held,
    the other's s.u. shrinks by √(1 − r²). When both are determined, the correlation rule below decides.
  - A Lorentzian term below zero is held at zero, also while the total width stays positive. It is tried once more at
    the end, as an undetermined optional term is: before the other widths and the decay are fitted it can fall below
    zero, and be positive in the whole model (silicon on SEPD from its second start). Still negative then, it stays at
    zero. (2026-12-26.)
  - An optional term enters only a stage of its own. The planned terms' reintroduction leaves it out, and the one fit
    frees it only when its own stage kept it, starting it at zero as that stage did: a pooled fit cannot show that one
    term lowers the objective. (2026-12-20, review.) One its stage held as undetermined, or a
    Lorentzian one held as negative, is tried once more after the plateau, alone, in a closing fit of its own named `reintroduction`, from the plateau's result with
    every kept term free: a term the early stages could not tell may be needed once the model is complete
    (Co₂SiO₄ 2 K: Lorentzian Y is undetermined before the magnetic stage and determined after it, as FullProf finds).
    It runs as an optional stage does. When a check names other parameters, they are held and the fit runs again with
    the term still free (the owner, 2026-12-20 17:25); it is kept only when that lowers the kept result's objective
    without them. When the check names the term itself along with others, the rest is fitted without them all. When it
    names only the term, nothing new is left to fit. If no fit is better, the kept result stays as it was and the term
    stays held; what a physical check named is not released by the one fit either (Y₂O₃: freeing X makes Y1's tensor
    fail). Each stage row lists in `pending` what of its holds the closing fits free again, set when they begin.
  - A check that refuses a fit names what it held, and the held refit follows on every path: a stage with nothing of
    its own left refits what the earlier stages kept, the release of an FCJ tie keeps the tie and refits without the
    direction a check named, and what a check refused in a one fit that was not kept is held in the refit after it.
    (2026-12-20, review.)
  - An optional broadening, mixing or asymmetry term (a Lorentzian one, a phase's size, strain and strain model, the pseudo-Voigt mixing,
    the Berar-Baldinozzi terms) starts at zero when a stage first releases it. An FCJ aperture, tied or alone, starts from the
    project's value (see *FCJ apertures*): near zero the profile depends on its square, so a fit from there cannot move
    it. A base rise or decay does too, as there is no peak with it at zero; a higher-order rise or decay coefficient
    (`_1` and up) is extra asymmetry, starts at zero and is held at zero (the owner, 2026-12-20 18:40). A hold at zero
    stands while the fit stays as good without the term (the owner, 2026-12-26). So one that does not lower the
    objective is held at the project's value, as any term is. An undetermined one is
    judged by that condition at the end (see *Determined parameters*: the F-test after the last closing fit). Neither the start nor the hold is at zero where the
    model with it at zero is not valid: where its base term alone is not positive there is no peak, and where the engine
    refuses the zero start, or the fit from zero ends above the kept objective, the coefficient is tried again from the
    project's value, as a base rise or decay starts; such a term is also held at the project's value, never at zero
    (2026-12-24; Ho2BaCuO5 on WISH has a negative base rise in three banks and 0.00005 in the
    fourth: with its `rise_alpha_1` at zero the engine refused three fits and the fourth rose to χ² 85 000, with
    `decay_beta_1` at zero on one bank the reflection box overflowed, so five of its terms were given up that FullProf
    determines).
    The one fit starts from the project's own values, so it can still catch a worse end.
  - A parameter whose s.u. is zero or missing is undetermined. A closing fit that gives no s.u. at all holds none.
  - What any fit of the sequence held for a physical check is not released again by the one fit, also when a later fit kept it.
  - A fit that only puts held terms back may end with a higher objective.
  - The report lists each held parameter with its value and why: `undetermined`, `negative`, `not_lower`, `correlated`
    or the physical check. The list names the terms of undone and rejected stages too, each parameter once, and the reason
    tells the kind; a copy of a shared value is not listed when the shared parameter is fitted. Its stage table gives
    each fit's Rwp next to its chi-square.
  - Why: on Co₂SiO₄ (D20, 2 K) X = −0.007(29) and Y = 0.033(19) were refined together, strongly correlated; with X held at zero
    the fit is as good and Y = 0.0289(49). Toby's GSAS recipes release the two terms one at a time and keep those well above
    zero; McCusker et al. (1999) advise against refining both of a strongly correlated pair.
- **Hand-back.** A strong pair between two accepted parameters that no held limit covers, missing covariance, a failed
  reduced-set fit, no remaining subset, a failed or unavailable check, missing prerequisites or an engine refusal stop
  the sequence at the last accepted state with a typed reason.
  A stage whose hold-and-retry refit still fails, whose fit ends above its start or whose fit the engine refuses, is
  the exception: it is undone (status `undone`, the failure in its reason) and the later stages run. A reintroduced parameter that fails its
  check again, or a kept one that fails one there, is held and the rest are refitted at once in the same reintroduction row, down to what was kept before, whose reason keeps the
  failed check as a stage's keeps a physical hold's. The report table names an undone trial's cause only from the
  row's record, the check its reason names or the strongest pair when the retry removed one of its members, ahead
  of the trial's stopping rule. (Amended 2026-12-14: a WISH bank's width run to NaN ended the Auto fit before
  the ADP and coordinate stages.)
  A stage that the engine refuses because an experiment's peak width is no number is first fitted once more with the
  width terms earlier stages kept for that experiment held at their accepted values: all of them, a sample's size and
  strain too, or for a constant wavelength only the Gaussian or the Lorentzian ones where the refusal says which. The
  calculation after a fit covers the excluded regions, which the fit does not, so a width can fail there after a fit
  that ended well. Left out are a stage of optional terms, a stage that frees a width term itself, and the closing
  fits. The next fit has the widths free again; those that no later kept fit frees end held, with the rule
  `engine_refusal`. The stage's row says what was held and why. Where a further retry of that stage puts a term of an
  earlier stage back and an experiment, or the whole, ends worse, the second try holds such a term at its accepted
  value, also where zero is neutral. Any failure of the retry that names nothing more to hold, a second refusal and a
  fit that did not converge included, undoes the stage with both reasons, and the later stages run. (Amended 2026-12-26.)
  A failed check that names its parameters (a scale, a cell, a width's terms, a displacement or its tensor, an occupancy,
  an extinction, a value that is no number) never hands back once a stage was kept: they are held and the rest of the
  stage is fitted again, and a stage with nothing left is undone and the next one runs. (Amended 2026-12-20, owner.)
- **Stop.** A Stop during the one fit or the refit leaves the project as it was, as a Stop in a stage does. The report
  then has the rows of the fits that were shown and no result, also when the last calculation was already running.
  Every stage is completed or skipped. After the last, at most one more same-set fit tests
  `|χ²ᵣ,new − χ²ᵣ,old| ≤ 0.001 × max(1, |χ²ᵣ,old|)`. The final reintroduction and plateau fits each have their own
  `terminal_trials` row and stopping rule. The `stages` list describes the plan. A rejected plateau fit leaves
  the accepted result in place and ends at the pass limit.
- **One fit.** Whether the sequence completed or handed back, it then fits everything its stages set out to free,
  once, from the same start. When that fit converges, passes the checks, the correlation rule included (a pair the
  stages took apart is not published whole for the lower objective two free members always give; 2026-12-19), and
  ends with a lower objective, it replaces the stages' result and the sequence completes with `one_fit_lower`; the report's `one_fit` row records it either
  way (the report text lists it after the stages, 2026-12-18), with its strongest pair (the stages' correlation rule shaped their own path; the plain fit reports its pair). (Amended 2026-12-14, owner: the ncaf WISH Auto fit stopped at χ²ᵣ 31.2 while one fit of the example's free
  parameters reaches 9.50. It ties atoms sharing a site as the ADP stage does, so the relation is
  kept whichever result is published.) When no stage was accepted, the fit is compared with the project as it was
  entered, before any relation moved a value, and so is every dataset fitted on its own: a relation that raises the
  objective does not make a worse fit look like an improvement. (Amended 2026-12-20.) So is a term that a first stage
  starts at zero: the start, the lowest kept sum and each dataset's own start are those of the project before that, in
  every stage and in the one fit. (2026-12-26.)
  It leaves out what a stage held for a physical check and the reintroduction could not free, which would fail the same
  check, and when it fails a check that names parameters itself it runs again from the same start without them. (Amended
  2026-12-20, owner: the Co₂SiO₄ D20 fit ended at χ²ᵣ 6.40 because its closing fits freed the Lorentzian Y each time.)
- **End against start.** (2026-12-26.) The rules above may hold a term that the project had at another value, so the kept result can
  end above the start. A small rise is their price and the result stands (Co₂SiO₄ on D20 at 2 K, fitted before, ends 0.04 %
  higher with Y and one moment component held at zero). When the weighted sum of squares ends more than 2 % above the start,
  and by more than 4 times the reduced χ² for each term held as undetermined at another value than the project had,
  the project is given back unchanged, as `handed_back` with `objective_rose`, or with the reason the run was handed back for
  already. Datasets fitted together are judged by their sum: over several stages one of them may pay more than 2 % for the
  others. Datasets fitted one by one are judged each, and one above the limit gives the whole project back. With another
  number of points the two are not compared. The report's `rise` gives both sums, the dataset when it is about one, and the
  terms held at another value than the project had; `trial` has the agreement of the result given up, and `held` the
  project's own values. Without a hand-back, `rise` notes a sum that ended from 0.001 % to 2 % higher, or the dataset of a
  joint fit that ended more than 2 % higher while the sum did not.
- **Mixed sites.** Before the ADP stage, atoms sharing a site in one phase get one shared isotropic displacement
  relation, reusing a matching one. Only the selected independent direction is freed. The peer follows as a dependent
  parameter unless explicitly fixed. A stage's `tried` list names the directions its attempts freed as parameters of
  their own: the following peer is left out until a retry makes it the independent one, and a direction a retry
  dropped stays listed, so `accepted` is always a subset of `tried`. `retry_removed` names what the retries held: a
  direction of `tried` or, for a physical check, one an earlier stage freed; a completed sequence's `held` list carries
  it unless the reintroduction fit, or the one fit adopted in its place, frees it again, and a hand-back lists no
  holds (2026-12-18). The sequence frees no occupancy itself (one the project frees goes to the
  closing stage) and a request to keep distinct ADPs wins.
- **A parameter a tie sets** (mixed sites, FCJ, moments) reads in the Analysis table as one a user's constraint sets:
  its Free box is clear and disabled, with the constraint as the reason. Adopting the sequence's result refreshes the
  fit marks of [ADR-0053](0053-what-a-fit-can-free.md). Disabling the tie or Undo gives the box back. (2026-12-20.)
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
  data to low enough angle, Larson and Von Dreele 2004, and GSAS-II keeps one (S + H)/L.) The decision is made per
  profile and is the same everywhere the sequence fits: in the stage, in its retries, in the reintroduction fit and in
  the one fit, so a joint fit ties every dataset's pair. A user relation counts whether it names the parameter
  directly or through an alias, and a retry that drops one of the pair holds the other with it. When nothing is left
  to free the stage is undone and the later ones run. A sequence run again on its own result finds the tie disabled by
  the release: the row is the sequence's own, so it is enabled again for equal values and released as before, and with
  two different values D/L is held, its Free box cleared. (Amended 2026-12-20.)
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
  - A fit's values and pattern are shown when it ends. When the sequence does not keep them (a physical check, a strong
    correlation, χ² no lower), the pointer clicks Undo and the kept values are back; only then are the boxes or the
    relations changed and Fit clicked again. The one fit of everything starts over from the project's own values by an
    Undo click of its own; after a trial that was not kept that one Undo goes straight to those values with the kept
    boxes, so one rejection is always one Undo, also when the trial ended where it began. The Undo takes back values;
    it puts back the sequence's relations only when no independent value differs. The boxes stay as the trial had
    them, so changing them is always the visible re-selection. A
    stage undone for the relation it added
    alone goes back the same way. Undo takes back the sequence's own values only: a value the user changed stays.
  - When the one fit of everything is undone and it had other boxes or relations than the kept ones, the kept boxes
    are ticked and Fit is clicked once more, from the kept values; its result is the one adopted, and its `refit` row
    is in `terminal_trials`. If this fit is undone too, the kept values stand. "Other" is judged from what the project
    shows before each Fit, never from the boxes asked for: the free independent boxes in the fitted datasets and the
    enabled relations with their definitions. It is judged after the Undo, against what the refit fits. The sequence and
    the desktop take that Undo from one function (`sequence_undo`), so both see the same project after it. With nothing
    other, the run ends on the Undo and keeps the last accepted result; the `refit` row is listed as `skipped`,
    `same_selection`, and the report and the chat say that nothing else could be tried (decision record
    2026-12-21 02:50). A sequence run without the screen ends the same way, so both keep the same result.
  - The Analysis table keeps its filters through every step: they change only when the pointer chooses a category to
    reach a box. A fit's other Free boxes can then be outside the category shown.
  - The boxes, the relation buttons, Undo and Fit are the real controls: the pointer's click is the one that acts. A
    control that cannot be clicked ends the sequence; the change is never made without it.
  - Undo, after an ordinary fit that failed as well, is never done without its click. When it cannot be clicked the
    rejected trial stays on the project and the answer says so; `undo_fit` clicks it later. Stop, a disconnect and the
    end of the turn still take the trial back at once.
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
    stage or by the ending: the sequence closes unpublished, the edit stays and every other value goes back.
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
