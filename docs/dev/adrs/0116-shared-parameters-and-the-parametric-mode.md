# 0116. Shared parameters and the joint fit of a scan

- **Status:** Accepted
- **Date:** 2026-11-26
- **Implementation:** ✅ Implemented
- **Priority:** High

Amends [ADR-0087](0087-experiment-sets-and-shared-parameters.md) point 3 (its 2026-11-17 amendment: the Free box does not become three-state; Shared is its own
column) and [ADR-0089](0089-series-views-shared-and-per-experiment.md) point 1 (the Shared section, now named Common). crysta's [ADR-0136] holds the solver and
the file format.

## Context

A temperature scan can be fitted as one fit in which chosen parameters take one value for every pattern, and a joint fit
can take one value for a parameter across its experiments. Programs that do this mark sharing as a tie by name or
equality (TOPAS, GSAS-II, FullProf, Jana); general fitting tools put a Share column beside Fixed (Origin, Mantid, Igor).

## Decision

1. **Two independent flags.** A parameter is fixed or free, and per pattern or shared. The four combinations are all
   valid. In Python, `p.free` and `p.shared` are booleans that never change each other.
2. **Mode.** Where a scan is declared the Fitting mode selector offers Sequential, Independent and "Joint: all patterns
   as one fit" (`_fitting_mode.type joint`), the joint fit of a project's experiments applied to the patterns of a scan.
   A file saved with the token `parametric` from before the rename reads as `joint`. Inside edi the scan's Joint fit
   is the fit kind `parametric` (`fit_kind`).
3. **Where it is offered.**
   - The Parameters table shows a Shared column, left of Free, in the Joint mode only, so Free keeps its
     place at the table's right edge.
   - The Shared title is a copy of Free's: its ▾ menu shares or unshares the shown rows (Shared, Not shared, and Mixed
     when they differ), as one undo step.
   - Any parameter a fit can vary can be shared, the scale and the background included.
4. **Groups.**
   - In a scan, a parameter is shared across the points (per bank in a series of joint fits).
   - In a joint fit, the same parameter is shared across every experiment, stored under the parameter Shared was
     ticked on. That row stays in the Analysis table and carries the group; the other members' copies leave it, as a
     user constraint's dependents do. While the phase of that parameter is off, a fit leaves its copy out, so the
     first copy whose phase is on carries the group in the fit, in the table and in Python's `free_parameters`; the
     file keeps the name.
   - A parameter that is not in every experiment cannot be shared: its Shared box is disabled and says so.
   - A shared group has one value and one Free flag: editing either on any member changes all members, as one undo
     step. A copy whose phase is off takes them too, and stops the Free flag only when no copy can be fitted.
   - In a joint fit, a parameter with no copy in another experiment (every structure parameter, or one only one
     experiment holds) is already one value for all experiments: its Shared box is disabled and says so. In a scan every
     point has its own copy, so structure parameters keep the box.
   - Shared never adds, changes or removes a user constraint. A parameter any of whose copies a user constraint sets
     (a dependent) cannot be shared: its Shared box is disabled and its tooltip names the constraint, as Free does for
     a parameter it cannot free. To share it, the user removes the constraint first.
5. **Values.** Checking Shared sets every member to the value of the row it was checked on, and the group starts free
   if any member was free; a file listing a shared name whose copies differ does the same. Afterwards Shared and Free
   stay independent. Unchecking leaves each member that value and flag as its own.
6. **File.** `analysis.edi` keeps the shared names in one `_parametric_fit_shared` loop, written in every mode when not
   empty. Nothing is written as alias or constraint rows. Loading drops names the project does not hold or that a
   relation sets, and gives a group the listed parameter's value and Free flag.
7. **Evolution.**
   - A parameter shared across the series has one value, so it is not offered as a curve.
   - In a series of joint fits, a parameter of every experiment tied the same for all is listed once under Common,
     read from its first experiment's rows.
   - The words follow the app's: Evolution's box reads "Common" / "Per bank" for the banks of one measurement and
     "All experiments" / "One experiment" for several experiments (the owner, 2026-12-12).

8. **Colours and marks** (amended 2026-12-08, 2026-12-16 and 2026-12-22). Free check boxes take the free value's green;
   Shared's check boxes are indigo. A shared value is indigo, a value a constraint or another value gives is grey (the
   Analysis page hides those rows); no magenta. After the value's digits, in its colour, one small mark of one design
   (the owner, 2026-12-16): a rounded square with the sign cut out, four icons of the app's own icon set
   ([ADR-0127](0127-shared-icon-fonts.md); `value-shared`, `value-user-constraint`, `value-symmetry`,
   `value-computed` in enhantica/motif, one design in every style, the sign cut out of the filled rounded square; Light
   and Technical cut it as a line a little heavier than their drawn lines, since a cut reads thinner than a stroke): a **chain link** for a shared value, a **head and shoulders** for a
   value a user constraint sets, a **mirror** for one symmetry fixes or ties, a **square root** for one computed from
   other values (an anisotropic site's Iso/eq, which crysta derives from the tensor and no user wrote:
   `Parameter::computed`, set where crysta's relation names no declaring constraint). The marks carry no numbers and
   appear wherever a parameter value shows: tables, fields, sliders and their popups, through one model (`ValueBadge`:
   the kind, its icon and its words) and one drawing (`ValueMark`: the icon at the small icon size, its drawn middle on
   the middle of a capital, as ADR-0017 §10 places every icon beside text). The value stays plain text; the host keeps
   the mark's width in its right padding, so the digits and the mark together sit where the digits alone did, and the
   mark hides beside the text being edited. In a narrow column the mark still stands whole after the value: the number
   shows fewer digits, and where no form of it fits it is cut at the mark. The tooltip adds the mark's words to the parameter's name, and keeps them
   under the value where a narrow cell or the tooltip level shows the value alone: what the mark means is data about
   the value, not help. The popup shows the mark in its Value field, between the number and the
   unit, also while the value is edited; it is no part of the text, and hovering the field gives the words. A derived cell (|M|, a weight
   fraction) carries the computed mark. Each colour has a light and a dark tone and does not depend on the palette.
   (Until 2026-12-22 the marks were private-use glyphs of the bundled Edi Sans, appended to the value's text; the
   motif repository was outside the task's reach.)
9. **Sidebar**. While the table shows Shared, the sidebar's Auto and Full widths grow by that
   column, from the same width rule, so no other column gives way.
10. **A running fit.** A Joint fit of a scan redraws the selected pattern, Meas vs calc and Evolution from each iteration
    (at most four times a second, the last always); the status bar shows its iterations and joint χ², and the results
    window its one outcome, never files converged or failed.
11. **Cores**. Preferences' one Cores for fitting (Auto: every core) is spent by the fit's mode: a single or Joint fit
    inside each calculation, a Sequential scan shared between the Parallel fits saved in its project, an Independent scan
    as that many files at once, a Joint fit of a scan as that many patterns at once, its point loop on that team; the
    setting's tooltip says so. Amended 2026-12-24: the cores decide how long a fit takes, never its results. A saved
    Parallel fits count above the cores is not cut to them: it shows and runs as saved, and the files of a batch run in
    parts, all from the batch's start (ADR-0020 §10). Before, from 2026-11-30, it showed and ran at the cores.
12. **The template and a fit again**. A scan fit never writes the template: the project keeps its values, and each shown
    dataset reads its own from the results files; saving after a fit writes the template unchanged. Fit on a scan whose
    every dataset is fitted or skipped fits them all again, each from its own latest result, as a new run; while some
    are not, it continues them. Reset fits clears the results, and the next fit starts every dataset from the template.
13. **Edits while a scan has results**. A value typed or dragged at the shown dataset is that dataset's pending start
    for the next fit, held in the running model only and never saved; in a Joint fit of a scan a shared value is the whole
    series' one start, and a newly shared group takes the clicked copy's value as it (one write for a row's Shared box
    and the header menu); unsharing drops it. The fit removes exactly the starts it used, on a free parameter or a fixed
    one. A save says how many edits not yet fitted it will not keep, and closing or reopening drops them. Neither a
    pending start nor the Shared list makes the results out of date. Undo removes a start. Free, the mode and every
    other edit reach the template with the template's own values kept; the template's values change only where no
    results exist. Reset fits clears the starts with the results.
14. **Removals**. When an experiment, a structure or a link is removed, a Joint group listed under it goes on under the
    next experiment's copy while two experiments hold it, and every other Shared declaration of a removed parameter ends,
    as does a Joint group that not every experiment left holds (point 4).
    An alias of a removed parameter follows its group, or refuses the removal and is named. Python follows the same rule,
    and a structure an experiment links, by a blank link too, is not removed. An experiment or a structure put in another's
    place is that one's removal for each name it does not bring.

## Consequences

- The "Same for all experiments" switch of ADR-0087 point 3 stays hidden; Shared in Joint mode takes its place without
  writing constraint rows.
- A Joint fit hands crysta each shared group as equality ties `<member> = <leader>`, built for that fit only and never
  saved or listed with the user's constraints; the result is the constrained fit's.
- The Joint fit of a scan is crysta's (its ADR-0136), for a scan of one experiment and for a series of joint fits, where a
  shared parameter is one experiment's, with one value at every point.
- The owner's checks of the app removed what the first design added beside Shared: the Differences group, a second
  axis and "Compare with" in Evolution, and the many-bank map (records of 2026-11-26).

## Alternatives considered

| Alternative | Verdict |
| --- | --- |
| A three-state Free box | Rejected by the owner: two checkboxes are clearer, and Shared can apply to a fixed value |
| Shared implies Free | Rejected by the owner: a fixed common value is useful |
| A sharing mark in the s.u. brackets | Rejected: not CIF |
