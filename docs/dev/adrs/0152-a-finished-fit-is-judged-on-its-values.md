# 0152. A finished fit is judged on its values

- **Status:** Accepted
- **Date:** 2026-12-22
- **Implementation:** ✅ Implemented
- **Priority:** High

## Context

The staged fit refuses a stage whose result is not physical (ADR-0124's physical check): a scale that is not positive,
a negative isotropic displacement, an occupancy outside 0 to 1, a negative extinction, a cell that is no cell, a
tensor that is not positive definite, or a Gaussian width squared or Lorentzian width that is not positive somewhere
in the fitted range. A plain Fit kept whatever the minimiser landed on and said nothing, so a fit that converged to
a negative width looked like a good one (the owner, 2026-12-18).

## Decision

1. **The same checks, after every plain fit.** When a fit's result is taken, the project is judged as a stage is: every
   value in scope through `edi::fit_value_failures` and the widths over each fitted range through
   `edi::fit_width_check`, both the staged fit's own code. A tensor that is not positive definite is already red
   through its definiteness warning (ADR-0027).
2. **Red in the cell, named in Messages.** Each value that is not physical is shown as a warned value in every cell
   and field that shows it, with the reason as its tooltip, for as long as it holds that value (`ParameterRegistry`'s
   fit warnings; a change of the value clears it). Messages lists one line per value, "After the fit, <name>: the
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
   result. Which terms were fitted is that fit's own record: the parameters its correlations and start rows name
   (`edi::varied_by_fit`), for a point of a scan the columns its results row has, and for a refused fit what was free
   when it was refused. The Free boxes are the next fit's and change neither a mark nor a line. Both hold for the values
   and the data they were judged on: a save that takes its rounded values, or anything else that changes them, has the
   result judged again. Whether they changed is told by one number over the parameters' values and by the identity every
   write to an experiment's data renews, never by a copy of the data. A fit stopped or refused without a result leaves the marks of
   the one still shown. A result shown before its pattern is calculated is judged when that calculation is done. The staged fit and
   the plain fit read one predicate per value and one width scan; the stage stops at its first finding, the plain fit
   reports every one. A Lorentzian width of 0 is a pure Gaussian, and fine, only where every Lorentzian term the width
   reads, a special reflection's own included, is 0 and none was fitted; else a width of 0, as terms that cancel or a
   fitted term that ends at 0 give, is not physical.
   crysta calculates no pattern with a width that is not positive, so there is none to take the reflections from in the
   very case this check is for: they are then placed by a copy of the project with plain widths, and the fitted widths
   are judged at them. After a fit the widths are judged at every measured point of the fitted range too, as a term can
   take them below 0 where the phase has no reflection; a stage is judged at its reflections alone.
   A fit the calculation refuses for such a width marks its values the same way.
3. **Nothing is refused.** The result stands as the fit left it; the user decides. The staged fit keeps refusing.

## Consequences

A plain fit's unphysical result is visible at once, where the value is and in Messages, with the same rules as the
staged fit, so the two never disagree about what is physical. The checks read the fitted project once per fit.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Refuse the plain fit's result as a stage is refused | Rejected: a plain fit is the user's own step; the staged fit's refusal is what makes it a sequence. |
| A dialog after the fit | Rejected: the results dialog already opens; the cells and Messages carry the judgement without another window. |
