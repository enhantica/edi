# 0171. Auto fit

- **Status:** Accepted
- **Built:** yes
- **Date:** 2026-12-26
- **Decided by:** the owner where a rule says so, else the maintainers
- **Kind:** reference
- **Read when:** you change what Auto fit frees, in which order, what it keeps, holds or gives up, or how it ends
- **Theme:** fitting
- **Also under:** profiles and instruments
- **Binds:** `core/src/fit_sequence.cpp`, `core/include/edi/fit_sequence.hpp`
- **Check:** pending: the comparison of rule 30
- **Replaces:** the fitting rules of 0124 section 1

Auto fit is for a project whose model is roughly right and whose parameters are not fitted yet. Each rule stands here
once. [The annex](annex/0171.md) gives, under the same numbers, reasons, sources and examples, then what was dropped,
what is open and the results of the shipped examples. χ² is the weighted sum of squares, χ²ᵣ is
χ² / (N − P). CW is constant wavelength, TOF time of flight; a rule that names neither holds for both.

## Rule

1. **What it promises.** Auto fit is one function for the app, Python and the assistant; it ends no worse than
   it began within rule 26, gives up no term that the data determine, and names every term it held and why.
2. **What it fits.** The Free boxes are the user's choice: it fits those and no others. With no box ticked it fits the
   groups of rule 5. Occupancy, texture, wavelength, sample displacement and transparency are fitted only when the
   project frees them.
3. With no box ticked, a loaded instrument file is not fitted: every instrument parameter of that experiment stays. The
   zero offset, of 2θ or of time, is fitted. (The owner, 2026-12-25.)
4. With no box ticked, a size or strain model is fitted beside a loaded file, and a surface roughness model always. No
   model is switched on. A file without such a model gets a message that nothing fits the peak widths.
5. **The order.** Groups are added one after another, and what was kept stays free:

    | Data | Order |
    |---|---|
    | Powder CW | scale, zero offset and cell; background; Gaussian width; optional shape terms; X-ray: Kα ratio, absorption; displacements; coordinates; moments |
    | Powder TOF | scale, offset and cell; background; calibration; Gaussian width; optional shape terms; displacements; coordinates; moments |
    | Joint | the same, with the groups of one dataset fitted dataset by dataset, then the shared ones |
    | Single crystal | scale; extinction; coordinates; displacements; moments |
    | All | last, what the project frees and no group has; then size and strain terms |

6. Calibration needs an anchor: a fixed cell, another dataset with the same phase, a given, or a held linear term. The
   Kα ratio and absorption need one given by the user. The wavelength needs a fixed cell or another dataset.
7. A missing background is estimated first and held in the first group. A background the project has is the user's.
8. A shape term beyond the Gaussian width (Lorentzian, mixing, asymmetry, rise, decay, size, strain) is optional: it has
   a step of its own, Lorentzian first, lower order first, and is kept only when χ² falls. (The owner, 2026-12-20.) The
   coefficients of one directional strain model are one term.
9. An optional term starts at zero when first freed (the owner, 2026-12-20). Not so an axial divergence aperture or a
   base rise or decay. A higher rise or decay term (TOF) that the model cannot take at zero, or that ends worse from
   there, is tried again from the project's value.
10. **What it ties.** The two apertures S/L and D/L of one profile (CW) are fitted as one value. After that, S/L alone
    is tried with D/L held, and kept only when χ² falls. Two different values set by the user are left alone. (The
    owner, 2026-12-19.)
11. Atoms on one site of one phase share one isotropic displacement, unless the user asks to keep them apart.
12. A magnetic-only phase beside its nuclear phase has scale_mag = scale_nuc (V_nuc / V_mag)². On a difference pattern
    the magnetic scale is not fitted. (The owner, 2026-12-19.) A tie the user made is left alone.
13. **What it keeps.** A term is *undetermined* when its value is less than 2 s.u., or when it has no s.u. This is asked
    after every fit, of every fitted parameter. (The owner, 2026-12-20.)
14. An undetermined term is held only where the fit stays as good (the owner, 2026-12-26). Measure: of two fits, one
    with the terms held and one with them free, F = (χ²_held / χ²_free − 1) (N − P) / n is at most 4, with N − P of the
    free fit and n the number of terms. The last round of rule 25 asks this of each held term. Above 4 the term stays
    fitted, and no later fit asks rule 13 of it. One held away from zero that is determined there (rule 13)
    stays too, when χ² fell.
15. A term held as undetermined goes to zero where zero means that it is absent: a width, mixing or asymmetry term, a
    moment component, a mode amplitude, a strain coefficient. Any other goes to its value before its step. (The owner,
    2026-12-20, for CW.)
16. A term whose step did not lower χ² goes back to the value the project had. It is never set to zero for that.
17. A Lorentzian term below zero is held at zero, even where the whole width stays positive. (The owner, 2026-12-20.)
    It is tried once more at the end (rule 25) and stays fitted only when it is positive there.
18. Any other value that cannot be is held at its last kept value and the rest is fitted again: a scale or cell not
    above zero, a scalar extinction below zero, an occupancy outside 0 to 1, a tensor that is not
    positive definite, a negative Larson form, a width not above zero at a reflection.
19. Two terms with |r| above 0.99 are not fitted together (the owner, 2026-12-01). The undetermined one is held; if both
    are determined, the newer, then the higher order.
20. A correlation that a limit of the model makes is not counted between two kept terms. Nor is it between two new terms
    when the fit started at that limit and none of the limit's terms moved by more than 0.1 s.u.
21. In a joint fit the sum of χ² decides, and in no step may one dataset rise by more than 2 %.
22. **When a step fails.** One test decides whether a fit replaces the kept result, for every fit of the run: it
    finished; rules 8, 13 and 17 to 21 hold; χ² did not rise. What a refusal names is held and the rest is fitted again.
    With undetermined terms held, that fit counts as risen only above 4 χ²ᵣ for each of them that had another value
    before; with every new term of the step held, it may rise, and rule 27 is the limit. A fit with free Pawley
    intensities counts as risen only more than 2 % above. Both count from the lowest χ² the run has kept, its start
    included.
23. When that fit ends worse because a term kept earlier was put back, it is tried once more with the term at its kept
    value. When the engine refuses a fit for a peak width, the widths kept earlier for that dataset are held and the step
    is fitted once more; the next step has them free again. A step that still fails, or whose χ² rose, is undone and the
    next one runs. A failure that names no term to hold ends the run at the last kept result: no covariance, a dataset
    above the 2 % of rule 21, or two kept terms that became correlated. An optional term never ends the run.
24. The fits of a step may take 100 iterations together, or the project's limit when that is larger. More than 20 is
    reported as unusual. A step that uses all of them ends the run at the last kept result. (The owner, 2026-12-20.)
25. **How it ends.** After the last step, the held terms that are not optional are freed together once more; then
    everything kept is fitted again; then each optional term held as undetermined, and each Lorentzian term held as
    negative, is tried once, alone. Then all planned terms are fitted together from the start, without the terms still
    held for a check and without the optional ones that were not kept; the result with the lower χ² that passes rule 22
    stands. Last, in a run that completed, the terms still held as undetermined are asked by rule 14. If they are more
    than two, they are first freed together. If that is not kept, each is tried alone, the largest expected gain first,
    while more than 4 χ²ᵣ is left to gain. A kept term that such a trial leaves undetermined may be held in its place.
    If the last trial was undone, the kept terms are fitted once more and none is held.
26. χ² at the end is compared with χ² of the project as it was before the first value moved. A rise up to 2 % stands,
    and so does a larger one within 4 χ²ᵣ for each undetermined term held at another value than the project had. The
    report names the rise and the held terms.
27. After a larger rise the project is given back unchanged, with the reason. Datasets fitted one by one are judged
    each.
28. Stop gives the project back as it was. One Undo takes back a whole run.
29. The report lists each held term once with its value and the reason: undetermined, negative, did not lower χ²,
    correlated, no anchor, or the value that cannot be.
30. **Before a release.** Auto fit is run on every shipped single example with the last published version and the new
    one. No example may end above the published one by more than 4 χ²ᵣ for each additional held term, or take more than
    twice as long. Run it with the boxes as shipped and with none ticked, beside the plain fit.
31. **For the code.** A new kind of data or parameter gets its place in rule 5 and its zero in rule 15 here first, then
    in the one table in the code. No other place chooses an order, a limit or a held value.
32. **The first fit.** What the user ticked or the caller gave is first fitted at once, from the project's values,
    optional terms too. What a check names is held, for at most 4 χ²ᵣ each, and the fit goes on. If it passes rule 22 it
    is the result; otherwise the steps run from the project as it was.
33. **A displacement below zero** is judged at the end: held at zero where rules 13 and 14 allow it, else kept
    with a warning, the run called not physical. (The owner, 2026-12-26.)

## Why

Written as code, the same project gives the same fit every time. A pooled χ² always falls when a term is freed, so a fall
alone does not show that a term is needed; a value within 2 s.u. of zero alone does not show that it can go. Rules 13 and
14 ask both. The sources are in the annex.

| Rejected | Because |
|---|---|
| Free everything at once | Far from the solution widths turn negative and pairs correlate; it stays in rules 25 and 32 |
| Judge by χ²ᵣ | It changes with the number of free terms; only χ² compares two fits of the same points |
| Zero for every term that did not help | A fitted value was lost: silicon went from χ²ᵣ 1.0025 to 66.96 |
