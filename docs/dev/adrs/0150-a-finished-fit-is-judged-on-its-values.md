# 0150. A finished fit is judged on its values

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
2. **Red in the cell, named in Messages.** Each value that is not physical is shown as a warned value in every cell and
   field that shows it, with the reason as its tooltip, for as long as it holds that value (`ParameterRegistry`'s fit
   warnings; a change of the value clears it). Messages lists one line per value, "After the fit, <name>: the
   occupancy is outside 0 to 1.", and one per width check naming its terms; a value outside its documented range
   (ADR-0053) gets a line too. The next fit replaces the lines; a new project drops them.
3. **Nothing is refused.** The result stands as the fit left it; the user decides. The staged fit keeps refusing.

## Consequences

A plain fit's unphysical result is visible at once, where the value is and in Messages, with the same rules as the
staged fit, so the two never disagree about what is physical. The checks read the fitted project once per fit.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Refuse the plain fit's result as a stage is refused | Rejected: a plain fit is the user's own step; the staged fit's refusal is what makes it a sequence. |
| A dialog after the fit | Rejected: the results dialog already opens; the cells and Messages carry the judgement without another window. |
