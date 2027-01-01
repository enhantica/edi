# 0152. A finished fit is judged on its values

- **Status:** Accepted
- **Date:** 2026-12-22
- **Implementation:** ✅ Implemented
- **Priority:** High
- **Forward constraint (binding on new features):** the staged and the plain fit judge a value by one check each, and
  which parameters a fit varied is read from the list that fit wrote, never derived later.

## Context

The staged fit refuses a stage whose result is not physical (ADR-0124's physical check): a scale that is not positive,
a negative isotropic displacement, an occupancy outside 0 to 1, a negative extinction, a cell that is no cell, a
tensor that is not positive definite, or a Gaussian width squared or Lorentzian width that is not positive somewhere
in the fitted range. A plain Fit kept whatever the minimiser landed on and said nothing, so a fit that converged to
a negative width looked like a good one (the owner, 2026-12-18).

## Decision

The staged fit judges a negative isotropic displacement only at the end of its run since 2026-12-26 (ADR-0171); a plain
fit is judged here as before. Since the same day the lines of a finished single or joint fit stand below the tables of
its results window ([ADR-0045](0045-fit-results-tables-and-agreement-factors.md) rule 7) and no longer in Messages; the
cells stay red. Messages keeps the lines of a refused fit, of a scan's points, of widths that could not be checked and of
a value outside its documented range.

1. **The same checks, after every plain fit.** When a fit's result is taken, the project is judged as a stage is: every
   value in scope through `edi::fit_value_failures` and the widths over each fitted range through
   `edi::fit_width_check`, both the staged fit's own code. A tensor that is not positive definite is already red
   through its definiteness warning (ADR-0027).
2. **Red in the cell, named in Messages.** Each value that is not physical is shown as a warned value in every cell
   and field that shows it, with the reason as its tooltip, for as long as it holds that value (`ParameterRegistry`'s
   fit warnings; a change of the value clears it). Messages lists one line per value
   (since 2026-12-26 not for a single or joint fit, whose notes say it), "After the fit, <name>: the
   occupancy is outside 0 to 1.", and one per failing experiment, phase and width family (a Gaussian and a Lorentzian
   failure of one phase are two lines) naming the width terms that width reads (the experiment's instrument terms and
   that phase's own, the negative ones alone when there are any, so another phase's term is never painted) and the
   phase, so two phases failing on the same instrument terms are two lines; a CW doublet's second line is judged like
   the first, at its own wavelength, and crysta hands both of a line's widths over even where the pair makes no
   profile; a width crysta cannot evaluate, or one no term holds or no family explains, gets a line in words with no
   cell marked; a bank with no reflection in its range says so whatever another bank found; a value outside its
   documented range (ADR-0053) gets a line too. The marks and lines belong to the fit result shown and the data it
   describes: one function (`ProjectViewModel::syncFitMarks`) sets and clears them after a fit of any kind, when a
   project opens, after Undo and Redo, when another point of a scan is shown and when new data or an edit drops the
   result. Which terms were fitted is that fit's own list: the result names every parameter it varied, with the value and the
   uncertainty the fit gave it (`FitResultRecord::members`), written when the fit ends, saved in `analysis.edi` and
   never derived later (`edi::varied_by_fit` reads it). The list is of
   a fit of the project, a plain, staged or joint one. A scan writes none: a shown point names nothing, so it gets no
   verdict on a fitted width, and its row in the results files says which s.u. are undetermined (ADR-0026). A project saved before the
   list existed has none, and none is made up for it: its widths are not judged, and a line says that they cannot be
   before a new fit. The Free boxes are the next fit's and change neither a mark nor a line. A change of a parameter's
   sharing, or a constraint on it, ends its row, and Undo brings it back. Both hold for the values
   and the data they were judged on: a save that takes its rounded values, or anything else that changes them, has the
   result judged again. The marks "poorly determined" and "correlated" belong to the same list.
   Whether they changed is told by one number over the parameters' values, one over the list, and the identity every
   write to an experiment's data renews, never by a copy of the data. A fit stopped or refused without a result leaves the marks of
   the one still shown. The widths a fit was refused for are marked beside them, judged by what that fit was varying, until a value
   or the data change or the next fit ends. A result shown before its pattern is calculated is judged when that calculation is done. The staged fit and
   the plain fit read one predicate per value and one width scan; the stage stops at its first finding, the plain fit
   reports every one. A Lorentzian width of 0 is a pure Gaussian, and fine, only where every Lorentzian term the width
   reads, a special reflection's own included, is 0 and none was fitted; else a width of 0, as terms that cancel or a
   fitted term that ends at 0 give, is not physical.
   crysta calculates no pattern with a width that is not positive, so there is none to take the reflections from in the
   very case this check is for: they are then placed by a copy of the project with plain widths, and the fitted widths
   are judged at them. After a fit the widths are judged at every measured point of the fitted range too, as a term can
   take them below 0 where the phase has no reflection; a stage is judged at its reflections alone.
   A single, joint or staged fit judges its widths before it hands its result over and off the GUI thread
   (`edi::judge_fitted_widths`). The marks and the notes take that finding while they ask about the same varied
   parameters and everything the calculation reads is the same (ADR-0102). They judge for themselves, on the GUI thread,
   when either differs, when a pattern was not available to the fit, after a refused fit, and when a Stop ended the
   judging. A Stop pressed meanwhile ends a single or joint fit as one between iterations does: with its partial
   result, the values it had reached (ADR-0020), or with nothing written back where one of several experiments was
   fitted alone (ADR-0081).
   A fit the calculation refuses gave no result, so the marks stay those of the result still shown. Where a width is
   why, Messages names it, judged by what that fit was varying, taken as it was admitted; the line goes with the next
   fit or change of the values or the data.
3. **Nothing is refused.** The result stands as the fit left it; the user decides. The staged fit keeps refusing.
4. **An uncertainty is known, unknown or none.** A parameter holds crysta's own type for it, so the two programs cannot
   read it differently: known is a number, 0 included; unknown is what a fit leaves where the data do not determine the
   value, and what follows from such a value where it matters at the solution; none is what a value has that no fit varied, free or not. The free flag
   and the relations never change it, a value somebody types or drags ends it (point 5), and a save rounds a known one but changes no state, but for the two cases below. The Report and the table show
   the number, "undetermined" or nothing. Python's `Parameter.uncertainty` is the number, or `None` for the other two, and
   `Parameter.uncertainty_state` reads the state with its number, and sets it but for unknown: `("known", 0.02)`,
   `("unknown", None)` or `("none", None)`; the start values have the same pair of properties. Setting `uncertainty`
   to a number makes it known, and to `None` none; unknown comes only from a fit, so setting it is refused. Where no list
   holds it, as after Undo, a free value's unknown is written `v()` and is none when read, and a save takes it so. What symmetry
   or a constraint sets has no uncertainty of its own: a save and an open give it the one that follows from its sources,
   so the open project and its reopened files agree. With a fit held it follows with the fit's correlations. With none
   (never fitted, or the fit undone) it follows without them, and one whose sources have none keeps what its file says;
   so does what a constraint computes from several sources, because that number may hold a correlation the undone fit
   took with it. A source without an uncertainty counts there too: a fixed one is saved without, also where the undone
   fit varied it. Undo gives each of them the uncertainty it had before the fit, from its start row or the session, and
   one that had none the one that follows from the restored sources. It gave 0.0 for none before, and a parameter made without an
   uncertainty has none now. `Project.fitted_parameters` gives the list of point 2, or `None` for a result that has
   none.
5. **A value typed after a fit has no uncertainty, and the fit's record stays** (the owner, 2026-12-24). The
   uncertainty was the fitted value's; the typed one was not determined. Typed is a number put into a cell or a field,
   dragged with a slider, set in Python (`parameter.value = ...`), by the assistant, or written over another in a
   file's text, where the bracket left behind the new number goes too. Not typed are what a fit, Undo, Redo, a load, a
   save's rounding or a change of units or form writes, and the same number again, in the digits its uncertainty gives
   it. An uncertainty given on purpose stays (`put_value`). What symmetry, a constraint or sharing sets from it has
   none from it either, at once and not at the next save (`apply_relations`); of several sources the others still
   count. What follows takes what its source has now, always: the fit's list never outranks it. So the fit's own
   number typed back has no uncertainty, and nothing that follows from it has one, in the open project as in its
   reopened files; only Undo brings it back. A fitted value that was fixed when the project was saved is written
   without its uncertainty, so after opening neither it nor what follows from it alone has one. The Report and the
   table still show the one the fit's list has for it, as long as it is fixed with its fitted value. What a constraint
   computes from it and other sources still takes its uncertainty and correlations from the fit's list, as long as it is
   fixed with its fitted value and another source has an uncertainty; the others alone would give a number no fit found
   (2026-12-25). Freed again without a new fit it counts as typed, and the fitted value typed back into a fixed one
   counts again. A value worked out from the constraint in turn, such as a bond length, counts only the sources that
   have an uncertainty now. The fit's record keeps its numbers,
   its list included, and says "changed since the fit" with the names of the listed values that have another number
   now (`changed_since_fit`): the outcome in the status bar turns to the amber "Outdated" that a scan's results have
   after a change of the template, with the names in its tooltip, the window of fit results has the note above its
   table, and the report has a line in its fit result. The line above the chart gives Rwp and χ² only while the status
   bar shows that fit's result: not when it says Outdated, nor after a fit that was refused or stopped. The mark is
   worked out from the list and the present values, in the digits a file has, and never stored, so it is there after
   opening too; Undo ends it, and so does the fit's number typed back.
   The same holds for the points the fit used (`fit_points_changed`): the result is outdated after a region or a
   reflection was excluded or taken back, in one experiment of a joint fit too. The fit's record holds, for every
   experiment that took part, held ones included, which points it had (`_fit_result_bank.points_digest`) and its weight
   (`_fit_result_bank.dataset_weight`) (the owner, 2026-12-31). So a region moved over as many points is noticed after
   opening too. The digest is of the measured numbers, which a file keeps exactly, so no save changes it; a single
   crystal's is of all its reflections and what chooses among them, as its fit keeps the reflections it began with and a
   cell it moved can take one over a limit. A joint fit is outdated by another weight in the same way
   (`fit_weights_changed`), and by a fitted experiment that is gone: the points in its whole count are then more than
   its experiments' together. What is no part of the result: the fitting mode, as the record keeps the scope it had,
   Free boxes, limits and the rule that stops a fit.
   A file from before the two columns does not say what its fit was of. It is not called outdated for that. An opened
   project compares the number of points in the record with that of its powder data, and notices what is changed after
   opening. As nothing proves the result current (`fit_known_current`), a save leaves its figures and adds no columns;
   the next fit writes both. While a fit is outdated, by a value,
   its points, a weight, the model or a part that is gone (`fit_outdated`), a save leaves its record as it was, beside
   the fit's files (`analysis/results.csv`, `analysis/results_experiments.csv`). A save is no new fit: it calculates nothing for these
   two files and keeps them byte for byte, but for two changes of form. A file of an older version gets the present
   names and units, where a number changes only by the exact factor between the units; the project's own files change
   units only when you save ([ADR-0129](0129-crystallite-size-and-strain-per-phase.md) point 10). And when a scan
   whose data lie outside the project is saved in another place, its rows name those files from there. The
   tutorials' "open the saved result" and the assistant's `fit_result_current` ask the same condition. Other measured
   data end the fit instead: its result is cleared, so there are no numbers and nothing to call outdated.
   So does everything else the fitted pattern depends on (2026-12-31), while the project is open: a fixed value, such as
   a wavelength, a cell held fixed or an occupancy, and the model, such as an atom more or less, the space group or the
   peak function (`fit_inputs_changed`). When a fit ends the session remembers the calculation's inputs, without names
   and without the points, which are judged above, and compares them; no pattern is calculated for it. The tooltip names
   the values, or says "the model". A value a constraint or symmetry sets is named only where nothing it follows from is,
   and the digits a save leaves of a value with an uncertainty are no change. Names, titles, colours, notes, Free boxes
   and limits change no pattern, so they leave the result. Undo makes it current again, and an applied text keeps what is
   remembered. No file holds it, so after opening nothing is said of fixed values until the next fit.
   In a scan the result that is shown is judged: the scan's by its template, one dataset's own fit by its own values and
   points. Refit and the note over Evolution stay about the whole scan. With another dataset on screen that fit's
   values are not held, so nothing is said of them.
6. **A record of what is gone stops nothing** (the owner, 2026-12-28). A saved row of a finished fit that names a
   parameter, phase or dataset the project no longer has is checked and left out, and the edit or the opening goes on; a
   start value of no parameter of the fit is a typing error and is refused by name, as is an alias or a constraint that
   names nothing. The result then carries one mark, that the model lost something the fit used (`fit_lost_part`), which
   an applied text keeps, Undo and Redo move with the result and only a new fit or Reset fits ends, and with it Fit
   Results, the reports and the assistant call the result outdated. A saved file holds the mark in two
   ways: the fit's correlations keep their names, and the fit's whole count of points is larger than the sum of its
   experiments where one of them is gone. A project opened again shows no mark where neither tells.
7. **A value nobody fitted keeps the digits it was given** (the owner, 2026-12-25). A saved project opened again gives
   the same fit, so a value without an uncertainty is saved as the file or the person gave it, character for character:
   `54902.1875`, `0.50`, `1.50e-3`. `Parameter::given` holds that text beside the number, and crysta writes it only
   while it reads back as exactly the number held, so nothing has to clear it and Undo makes it count again. A number
   set in Python or by the assistant has its shortest exact digits. A free value no fit has reached keeps its text too,
   before its `()`. A fitted value that is fixed keeps the digits its last uncertainty gives it. A computed value has
   six significant digits, one converted to another type or unit included. So has a number a slider sets: it is
   rounded where it is set, so the open project holds what a save writes. The components of a moment typed in another form
   keep every digit, and typing one leaves the others as they are.
   A slider's limit is taken as it is. The change of units of an older file keeps every digit
   ([ADR-0129](0129-crystallite-size-and-strain-per-phase.md) point 10). A conversion and a constraint drop the text
   a value was given with, whatever number they give; a copy of another parameter takes that one's text. An
   uncertainty comes first: beside one, a value has the digits it gives, typed again or not. In the Text tab a number
   whose digits are changed is
   taken as typed; one whose digits stay keeps its exact value, also when its uncertainty is changed.

## Consequences

A plain fit's unphysical result is visible at once, where the value is and in Messages, with the same rules as the
staged fit, so the two never disagree about what is physical. The checks read the fitted project once per fit.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Refuse the plain fit's result as a stage is refused | Rejected: a plain fit is the user's own step; the staged fit's refusal is what makes it a sequence. |
| A dialog after the fit | Rejected: the results dialog already opens; the cells and Messages carry the judgement without another window. |
