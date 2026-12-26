# 0154. Surface roughness of a flat specimen

- **Status:** Accepted
- **Date:** 2026-12-23
- **Implementation:** 🟡 Partial
- **Priority:** High

## Context

On a rough flat specimen measured in symmetric reflection the intensity falls towards low angles, and a fit answers with
displacement parameters that are too small or negative. crysta calculates two corrections for it, Suortti's and the one
by Pitschke, Hermann and Mattern. edi needs one place to choose a model, on every surface.

## Decision

1. **The items.** `_surface_roughness.type` is `none`, `suortti` or `pitschke`. A model has two fit parameters,
   `suortti_a` and `suortti_b` or `pitschke_a` and `pitschke_b`, which start at 0, 0: no correction. The category belongs
   to the experiment, since all its phases share one surface. crysta writes it only when the type is not `none`, so
   older projects save unchanged. A file that gives another model's item is refused. An experiment with a model is saved
   as `_edi.schema_version 7`, any other as 6, so an older program refuses the file instead of leaving the correction out.
2. **Which experiments.** crysta's one rule decides, and edi asks it: constant-wavelength X-ray powder Bragg data
   without a cylinder absorption. Choosing a model elsewhere is refused with crysta's reason, and so is choosing a
   cylinder absorption beside a model. Nothing changes in either case.
3. **What a model states.** edi has no item for the diffractometer's geometry. Choosing a model states that the specimen
   is flat and was measured in symmetric reflection. The tooltip of Type says so, and the names of a and b say how to
   read them. The group has no text of its own.
4. **Changing the model** keeps the other model's values until the project is saved. Undo and Redo hold the category as a
   section of its own (ADR-0149).
5. **Surfaces.** The app has a Surface roughness group on the Experiment page's Extra tab, only for an experiment that
   can have the correction. The core leaves the category out of the list for any other, as it does a preferred
   orientation at time of flight. A model an experiment holds although it cannot have one stays listed, so it can be set
   to none; the app itself never gets there, because another experiment type starts a new experiment and a project file
   with such a model is refused. Python has `experiment.surface_roughness_type` and
   `experiment.surface_roughness`, whose class follows the type. The command lines read the items, fit them and save
   them; there is no command of its own, as for absorption.
6. **Exports.** An export to a program refuses an experiment with a model: none of the exports writes one yet.
7. **The standard fit** does not free the two parameters. They follow the same angular trend as the displacement
   parameters, so the user decides.

## Consequences

A fitted value can end outside its model's usual range. The value is kept. crysta names it when a fit ends, on every fit
edi runs, and edi names it when the project opens. The range comes from crysta and limits nothing a user types.

A fit can also end where the factor is negative at a peak, which no surface does. crysta then says the fit did not
succeed, and why. edi carries that as its own status, `NOT_PHYSICAL`: **Not physical**, in red, in the fit results, the
scan table and the reports, and `success` False in the project file and in Python. The values are kept, so the user can
look at the fit and change it. A calculation without a fit shows crysta's warning.

A scan is judged by one of its datasets: the first that is not physical, else the first that failed otherwise, else the
last. The machine report and `scan_outcome` in Python give that dataset's fit whole, with its name: how it ended, its
agreement and its values. The other fields of the Python result are the last dataset's. The project's saved fit result
gives how the scan ended and that dataset's name, without numbers: it lies beside the start values, which no scan fits.
The R factors, χ² and counts of a dataset are in its row of the results file and in the scan table. A parametric fit is
one fit of all its datasets, so its saved result has its own χ², reduced χ², counts and iterations, and no R factor. Its
report names the dataset whose values it lists (`x-edi.values_of`, `values_of` in Python). The assistant gets both
names, and null for a number the fit does not have.

The saved fit result says what was fitted: `_fit_result.scope` is `single`, `joint`, `independent`, `scan` or `series`.
After an independent fit `_fit_result_bank.exit_reason` says how each experiment's own fit ended. Exports, reports and
saves read these and not the fitting mode set now, so a change of mode or of scan settings, saved and opened again,
does not give the result to another fit. One place in the code answers whose outcome and numbers a saved result holds for
an experiment, for a scan's start dataset or as a whole (`core/include/edi/fit_reading.hpp`), and every page, report
and export asks it; `tools/checks/fit_readers.py` lists the other code that touches the saved fields and refuses a new
reader. The list is an inventory by line, not a proof that each listed line reads the right fit.

A single fit of one of a scan's datasets also says which: the saved result's message is the outcome with the dataset's
name, `done (T005.xye)`. The fit's own writer puts both there together, so a later fit of other data replaces both. The
dataset list and the Evolution page give a dataset a single fit only by that name. A result without a name is the
project's own, and no dataset shows it. `analysis/scan-run.json` does not decide whose fit it is.

A saved fit result belongs to the data it was fitted on. Linking or locating the data folder removes it, at the same
place too, as other data can have the same file names there: the project is not fitted until the next fit. A change of
the scan's template file removes a result without a name. A result that names a dataset whose data the project does not
hold is history, and so is one in a scan that declares no template file, as the first file of the folder can be another
one by now. No page, report or export takes it for the fit of the project's own data. Whatever shows it names the
dataset and says that its numbers are the fit's and were not checked on the saved, rounded values. The Evolution page
gives it no point, because the project no longer holds its unrounded values.

What removes a fit result also removes what the fit left on the parameters: the mark that it fitted them, their starts
and undefined uncertainties. A start value the user set stays. A report of a project whose fit is history shows none of
them. What a scan's row fitted is read from the starts in the row, not from the parameters that are free now; a row
without starts, of an older project, is read with those.

Only the saved fit result is removed, not the finished rows of a scan. Those stay in `analysis/results.csv` when the
folder is linked or located, and they are matched to the data by the path or name they were saved with, not by the
content of the files. Rows of another folder are kept but not shown (ADR-0069). If the files were replaced by others under the same path, the rows of the earlier data are shown
for them, and a resumed scan skips them, until Reset.

A result saved by an older version takes its scope once, when it is opened, and the next save writes it. Without scan
settings it is the project's own fit. Beside a scan the file does not say whether the scan or its template was fitted,
so the scope is `unknown`: the saved numbers stay in the file, and no page, report or export shows them as anybody's. An
older version opens the new file.

A save calculates the pattern again from the values it rounded, in a scratch folder, and then writes the project's files
once: a save that is refused leaves the folder as it was. The commands save before they report the fit. If those values
make the factor negative, the saved fit result says **Not physical**, and the results window and the command line's
report follow it. The report then also gives how the fit itself ended (`x-edi.status_before_save`). A save repeats none
of the warnings the last calculation gave.

A fit of one dataset of a scan is saved beside the data of the scan's template file. If it was of another file, a save
keeps the outcome and the numbers of the fit, because the pattern it calculates is of other data.

If the command cannot replace the results table, or a scan's pattern file, its report says so
(`x-edi.results_problem`, `x-edi.patterns_problem`) and the human one too. The same holds for the pattern file of an
earlier fit that cannot be removed. The earlier file then stays, and nothing in it says that it is an earlier one.

A curve calculated with a negative factor is not written to a CSV file, and a structure from such a fit not to a CIF
file or to another program's project. All are refused with the reason, because these files have no place for it that
other programs would read. The mark
is part of the curve and of the values of a shown dataset, so every export gets it with them. A fit that ended not
physical is enough too, even if the curve now shown has no inverted peak. Saving all datasets leaves out only those
concerned and names them. The CIF report of the whole project has the fit's status, or a remark in the experiment's
block when there is only a calculation. A pattern read from a file does not say whether it has an inverted peak, so only
a pattern calculated for the values shown goes into a file.

The pattern chart of the HTML, PDF and notebook report says **Not physical: negative surface roughness factor** in its
title. The data, summary and misfit the assistant reads have `calculated_not_physical`, null without a calculated
curve. A scan's report shows its start dataset, so it gives that dataset's status under **Dataset status** and the
scan's own under **Overall status**, with the name of the dataset that decided it. The Data table says in the heading
of its calculated column that the curve is not physical, so a report without charts says it too.

`calc` writes no calculated series for an experiment with an inverted peak. It takes out the one an earlier run wrote
and says so on the error output, because the series has no place for the mark. The NeXus data of an `.h5` project leave
the curve out for the same reason. In Python the measured data have `calculated_not_physical`, `None` without
a calculated curve.

A report says what the saved fit was of, not what the fitting mode and the scan settings would fit now. A fit of the
project's own data keeps its status and numbers after scan settings are added, and a scan keeps its **Overall status**
after they are removed; its numbers are then not shown, because the project holds only the scan's start values. The
fit results in the app and the `fit_results.txt` beside an exported project follow the same rule. A fit of one selected
experiment records which one it was.

## Alternatives considered

- A geometry item that switches the correction on: one more item to keep right, and nothing else reads it.
- The group with the reason in place of the choice, where an experiment cannot have the correction: no other category
  does that, and most users can do nothing with it.
- Neutron data, with a note that a and b only describe an angular trend there: no source supports the correction for
  neutrons.
- Removing the other model's values at once: trying a model and going back would lose a fitted pair.
