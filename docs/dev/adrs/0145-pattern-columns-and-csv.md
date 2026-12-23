# 0145. Pattern columns in .edi files and patterns as CSV

- **Status:** Accepted
- **Date:** 2026-12-17
- **Implementation:** ✅ Implemented
- **Priority:** High
- **Forward constraint (binding on new features):** a new calculated column of a pattern gets one name, `_data.<name>`
  in the experiment file and `<name>` in the CSV, and the CSV is written by `core/src/pattern_export.cpp` alone.

## Context

Users plot and compare patterns in other programs, and asked for the numbers of one pattern and of every pattern of a
scan. A scan keeps its parameters in `analysis/results.csv` and no calculated patterns, so they could only be read off
the chart one by one.

The experiment file wrote each structure's contribution under the pdCIF name `_pd_calc.component_intensities_net`, with
the order of its values in a second item, and the magnetic part under a third name of another category. A reader had to
join three places to know what a number is.

## Decision

1. The experiment file's `_data` loop holds `_data.intensity_calc_nuclear` and `_data.intensity_calc_magnetic` beside
   `_data.intensity_calc`. Each value is a list, one number per structure in the order of the `_linked_structure` rows,
   the background not included. Only enabled links take part. A structure has a magnetic part when it is magnetic and
   fitted by Rietveld, seen by neutrons; its magnetic value is written even when it is zero. A Le Bail or Pawley
   structure has one undivided curve, written as its nuclear part. A structure without a magnetic part has `.` in the
   magnetic list. A project without a magnetic structure has no magnetic column. With a single structure that is not
   magnetic neither column is written, its curve being `_data.intensity_calc` less `_data.intensity_bkg`.

   ```text
   loop_
   _data.two_theta
   _data.intensity_calc
   _data.intensity_bkg
   _data.intensity_calc_nuclear
   _data.intensity_calc_magnetic
   18.40  512.3  40.1  [310.2  95.6]  [66.4  .]
   ```

2. They replace `_pd_calc.component_intensities_net` and `_pd_calc_overall.component_presentation_order` in `.edi`
   files. A project with the old names still loads, and its next save writes the new ones. CIF files keep the pdCIF names.
3. A pattern's CSV has the same columns without `_data.`, and one column per structure in place of each list, named
   after the structure. A structure without a magnetic part has no magnetic column. A single structure that is not
   magnetic has one column, `intensity_calc` less `intensity_bkg`.

   ```text
   two_theta,intensity_meas,intensity_meas_su,intensity_calc,intensity_bkg,intensity_calc_nuclear[cosio],intensity_calc_nuclear[si],intensity_calc_magnetic[cosio]
   18.4,530,23,512.30,40.10,310.20,95.60,66.40
   ```

   There is one header row. The axis and the measured columns have as many digits as needed to read back the same
   value. The calculated, background and per-structure intensities have as many decimals as the measured intensities of
   that file, at least two (decision of 2026-12-19); where nothing was measured they keep every digit. A value that is
   not there, as the calculated intensity of an excluded point, is an empty cell. A single crystal's CSV lists its
   reflections instead. A curve with a negative surface roughness factor is refused
   ([0154](0154-surface-roughness-group.md)).
4. A file is named as the app names the dataset, without its extension. Characters a file name cannot hold become `_`,
   and a repeated name gets `_2`, `_3`. A joint series adds the experiment's name.
5. `_sequential_fit.save_patterns`, off by default, saves each pattern as its fit ends, in `analysis/patterns`, from
   the app, Python and the command line. The pattern is the one the fit left, from that fit's own result, not read back
   or calculated again. A fit writes files only for the datasets it fits: those fitted before, by an earlier run, get
   theirs from Save data. Each file is written whole under a temporary name and then put in place, so a stopped write
   never leaves part of one. Files are replaced. A dataset's files are written once its row says how its fit ended. They
   are deleted when the run is done with the dataset and its fit ended not physical or it could not be fitted, one with
   only a note or with a file missing included, as the older files would pass for the new fit's. A dataset whose row the
   run kept keeps its files. A file that cannot be made or written does not stop the fit; the fit says why.

   `analysis/patterns-index.csv` says whose pattern each of these files holds: the file, its dataset and experiment,
   whether it is current, and the χ² and iterations of its fit. The files have no place for it, and a name alone does
   not tell: when a scan loses a dataset, another one may get its name. A dataset keeps the name the index gives it. A
   file is current while the results have a row of that dataset with that fit. One that is not is removed when the first
   dataset of a run ends and again when the run ends; one that cannot be removed stays in the index as `pending` until
   it can. The index is beside the folder and not in it, so it can still be written when the folder refuses a change. In
   a project saved before the index, a file is taken for a dataset when its name can only be that dataset's; one that
   several datasets can have had is removed, and Save data writes it again. Files with other names are left alone. Only a sequential fit writes them. A parametric fit (Joint over a scan) writes none: its points are solved
   together and published as one set at its end, so there is no per-file result to save as it goes, and after it the
   user saves the patterns with Save data as CSV, All datasets; the setting's tooltip says so (decision of 2026-12-18).
   The setting is an output choice: changing it does not make the fitted rows out of date.
7. Saving all datasets writes into a new folder, `<scan>-patterns`, made in the chosen one; when anything of that name
   is already there the save is refused and nothing is written. The browser downloads `<scan>-patterns.zip`. It
   refuses the scan's own data folder. The size and folder answers are about the scan as it was when Save was chosen,
   its datasets as listed then, and the files written are those. Saving all datasets is unavailable, its menu item
   greyed with the reason, from a fit's Start (its data's download included) to its end, and while a project is saved
   or opened, in the browser too; Reset, Undo and Redo finish before the menu can be used again. It reads the results
   as they were last saved: they are copied once when the save starts, under the project's lock, which every writer of
   the project holds, and every file is calculated from that copy. A write another program left unfinished, its
   marker still in or beside the project (crysta's write journal, save folder or publication journal), refuses the
   save until the project is opened again, which completes or undoes it. A results file name that is there but is not
   a file refuses the save too, each saying why. The files are written into a hidden folder of the save's own,
   which takes the new folder's name, never replacing anything, once every file is there. Cancel works up to that
   rename, or up to the download in the browser, the zip's packing included, and then nothing is kept. A Cancel that
   comes too late is refused: the dialog, whose Cancel only asks and never closes it, stays open, says why, and the
   save finishes. The folder's name follows the
   files' naming rule, so any project name gives one. Saving the shown dataset saves the one shown when asked, under
   its name, as the chart shows it: a single crystal's calculated F² of a running fit's shown iteration included.
8. Changing the scan's Files to a group that leaves out the template's file makes the group's first file the
   template, as building a scan does; one Undo brings back both. A series of joint fits shows one Files per
   experiment, the pattern that picks that experiment's files; a pattern selecting a file another experiment's pattern
   selects is refused, since each measured file belongs to one bank.
6. A calculation or a fit that would write more than 500 files or about 100 MB asks first in the app. The count comes
   from what the app already holds, the scan's datasets and those its fit has processed, so asking reads no files. A
   fit that may take a new pass over every file, one with pending start values, is counted as one. A parametric fit is
   not asked about, since it writes no files.
   A linked scan whose datasets are known only once its data is downloaded is asked about then, without a count.

## Alternatives

- Keeping the calculated patterns of a scan in the project: they can always be calculated from the stored parameters,
  and 324 patterns are about 180 MB.
- One CSV for the whole scan: datasets may have different points, and a spreadsheet opens one pattern more easily.
- Saving a parametric fit's patterns during the fit, from the solved values or from the published results: each form
  either held every pattern until the set was published or calculated again from the published rows. Save data after
  the fit gives the user the same files.

## Consequences

`analysis/results.csv` holds values rounded to their uncertainties. A pattern calculated from them therefore differs
from the one saved during the fit: by up to 1 % of a peak in the three-file Co₂SiO₄ example, its χ² 3.95 instead of 3.89.

Programs that read the old names from `.edi` files need the new ones. The CIF report and the CIF exports do not change.
