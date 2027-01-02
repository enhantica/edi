# 0026. Scan datasets and their scale

**Amended 2026-11-13:** Browser delivery is multithread-only as of 2026-11-13 (ADR-0023 §3). The earlier single-threaded browser read exception no longer describes a shipped target; browser scan reads use the worker route.

- **Status:** Accepted
- **Date:** 2026-10-06
- **Implementation:** 🟡 Partially implemented: datasets, runs, the template dataset and the bounded read-ahead are shipped; the scale gate runs to 100,000 files
- **Priority:** High
- **Forward constraint (binding on new features):** nothing may keep an object per scan file in memory or read every file up front; a scan's results are stored only in `analysis/results.csv` and, for a series of several experiments, `analysis/results_experiments.csv` ("Two results files" below).

## Context

A scan project fits one template experiment against every file of a data directory, through
crysta's sequential driver (crysta ADR on the sequential fit). The app lists the files as
datasets, runs the scan and shows each dataset's result. Measured scans have hundreds of files;
the owner set the design target at 1,000,000 files so that the app never has to be redesigned for
a long experiment.

## Decision

1. **The file list is the only per-file state kept.** Listing the scan reads the directory, never
   the files (`edi::scan_datasets`, crysta's own listing). A file is read when it is shown or
   fitted. 1,000,000 names are tens of megabytes.
   A sequential or independent fit asks what a file holds just before it reads it, opening it once for that. A file
   of another format is left out with its reason, as in a scan read on demand and a series of joint fits (ADR-0088).
   Before the first fit only a file whose extension names another format is opened, and such a file refuses the
   fit (2026-12-24). Loading a scan still checks every file before the project takes it (ADR-0130).
2. **`results.csv` is the store of results** (with `results_experiments.csv` for several experiments, "Two results
   files" below). A run appends one row per file. The app reads the
   new row from the end of the file as each file completes, and the whole file only when a project
   opens or a run ends. No fitted model is kept per file.
   **Proposed 2027-01-02, not yet accepted:** after everything is shown, the app compares in the background the size and
   time of each fitted file with what this computer remembers of it in its local cache, and reads, a few at a time and
   stopped by a fit, a save that copies files or closing, only a file that differs or is not remembered.
3. **Bounded read-ahead.** crysta's driver reads at most four files ahead of the fit on a worker
   thread, so the fit does not wait for the disk; the single-threaded web build reads each file
   when it fits it.
4. **Views draw what is on screen.** The Experiments table and the selector popup are list views
   that create rows only for what is visible. The Evolution chart draws points through one scene
   graph item and, above 5,000 points, keeps the lowest and the highest point per x bucket.
5. **The gate.** A synthetic scan of 100,000 files, generated at test time from one data file, runs
   to the end. Peak memory after file 100,000 is within 10 % of the peak after file 1,000, and the
   median time per file over the last 1,000 files is within 1.2 times the median over files 1,001
   to 2,000. Flat memory and flat time per file at 100,000 files are what carry the design to
   1,000,000.

## Consequences

- A run's cost per file does not grow with the number of files done, and memory does not grow
  with the scan's length beyond the file names.
- The app's dataset views read `results.csv`; a results file edited by hand is what they show.
- Sorting or filtering the datasets by a fitted value needs a pass over `results.csv`; nothing
  indexes it.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep each dataset's fitted model in memory | Rejected: memory grows with the scan, 1,000,000 models do not fit. |
| Read every file when the project opens | Rejected: minutes of reading before anything shows, for files most users never select. |
| A database beside `results.csv` | Deferred: one more store to keep in step, for queries nobody asks yet. |

## Amendment, 2026-10: skipped and refused files

crysta writes no `results.csv` row for a file with no intensity above zero or one whose fit was refused before its
first step, records a file whose fit was refused after the solver ran as a failed row, and lists them all, with
each file's points skipped for an intensity at or below zero without an uncertainty, in `analysis/scan-notes.csv`. edi reads that file by one rule wherever it reads it (the results index, the live index
as rows arrive, and `edi fit`): the header, complete lines of four cells, `negative_points` a decimal integer of at
most 12 digits, `skipped_dataset` `True` or `False`, each scan file named once. A file that breaks the rule is an
explicit refusal of the index, not a silently different state. A dataset is **processed** when it has a row or is
skipped; Start, Continue, Reset, the live count and the scan summary count processed datasets, so a scan whose
remaining files are all skipped is complete.

`edi fit` ends with status 1 when a scan fitted none of its files, and says the first cause; a file whose fit did not
converge counts as fitted, and one refused after it began does not.

A skipped file sends no event of its own, so the live index reads the notes appended before each new row, and the
app indexes the files on disk again when the run returns, before the running bar closes: files skipped after the
last row count for every ending (complete, stopped, failed). A refusal while a run writes refuses the whole index,
as a full read would, and is shown at once; nothing more is published until the full read at the end succeeds.
When that read refuses too, the datasets, evolution and counts stay as last accepted, the run keeps its own
outcome (Failed, Stopped, else Refused), and no summary is built from the refused read.
A scan whose processed files were all skipped is still a scan that ran: it has a scan summary and run provenance,
and a single fit after it is recorded as the last run. `results.csv`, `results-provenance.csv` and
`scan-notes.csv` may be absent, but a path that exists must be a regular file (`edi::scan_state_present`, asked by
every reader before it opens one): a directory there is refused, never read as no results or as an empty file,
and a fresh run or Reset that sets the result files aside refuses it too.

A new pass empties the results file before its first dataset, and a Joint fit of a scan replaces the whole set at its
end, both before the event that tells of it. A dataset chosen in between is shown from the files as they are, without
values of its own where it has no row yet: the app reads the index again then. It accepts only what its own run
explains. A row the run has already told, or any row of a Continue, that is not the one read before is refused.

### Which values a dataset shows

A dataset's view is built from its row in `results.csv` when it has one, else from the template:

| State of the dataset | Value | Start | s.u. | Undetermined mark |
| --- | --- | --- | --- | --- |
| Results row | the row's | the row's | the row's | of a free parameter: a NaN, zero or missing s.u. |
| No row, or a row that was refused | the template's | none | the template's, unless unknown | never |
| Pending edit of a value, over any state | the edit's | none | none | never |
| Value of a running joint fit, over any state | the iterate's | none | none | never |

A single fit of a dataset puts its values, uncertainties and starts in the template, and may leave an older row of that
dataset. Right after the fit the dataset shows them. A view built again, after another dataset was selected, an Undo or
Redo of the fit, or a reopening, follows the table, so it shows the older row, or the template's values without a mark.
The run record names the file of the single fit, for its outcome in the list and for a save; the view does not ask it.
The report and the pattern export build a dataset's view by the same
table, so neither marks a template's value of a scan without results. A report whose datasets or results cannot be read
shows the template's values under the same rule.

The list of what a fit varied, and the names its rank left undetermined, belong to that fit (ADR-0152). A view built from
a row or for a dataset without one takes neither, so no other dataset, pending edit or fixed input is marked by them.

An edit of a shown value and a view built again go by the same list of pending starts, so both leave the value alone,
without an s.u., Start or mark. A shared value's start does so for every parameter that shares it.

## Amendment, 2026-11: bounded GUI sizing and pattern styles

The dataset selector's widths are measured in C++ with QFontMetricsF. Its option measurement is kept until its
font, model, text role or sampled text changes; fit-outcome changes do not invalidate a name measurement.
Small lists are measured in full; above 1,000 entries the sample is the first 200, as for long tables. The current
display text is measured separately, so a later, longer selected name fits too. QML binds the resulting widths;
it does not traverse the model or create delegates to measure selector text. Measurements queued in one event
turn are combined, and changing the selected dataset does not remeasure the sample.

The Pattern chart requests just the displayed dataset's measured style, with the same palette rule as Stacked.
The palette lookup tests only enough free positions to decide whether the palette is exhausted; it never
allocates a position per dataset to compute one colour. Repeated publication of the same immutable correlation
table reuses its matrix; a different table or a change from row data still rebuilds it.

This repairs the selector and pattern-style work added after the original streaming fit. The existing table
delegate sampling is retained; replacing that sizing machinery throughout the app is separate work.


## Folder loading and template-first workflow

The measured-data Load menu accepts a whole local folder. It lists supported data filenames on a worker,
then asks how the files become experiments, as for several selected files (ADR-0017 §4), and uses the existing
`loadDatasets` route: for a scan, one scan declaration and only the first file loaded as the template. Linked, it
copies and hashes no data files. Several selected files continue to use the same route.

A loaded scan stays in Single mode for the template fit until the user chooses Sequential or Independent.
Option-list replacement publishes a revision, and every type selector observes it when locating its stored token;
changing an option list cannot leave the selector showing its first entry in place of the actual mode.
Evolution is visible whenever the project has a scan, including while the template is fitted in Single mode.
The dataset-choice explanation wraps inside the dialog. Empty collections use “No … yet”; a failed search keeps
its search-specific wording.


## Fit conditions in the result row

The scan index accepts the four `fit_result` condition columns written by crysta, validates their numbers and
termination, and reads each dataset's reason from the same row as its result. Live file-completion events carry
that reason directly; they no longer open a provenance file for every fitted dataset. The old separate ledger
is read only for a legacy CSV without the condition columns. The driver's backward-compatible migration owns
combining and removing that legacy file. Reset and Undo still preserve a legacy sidecar when an old project has one.


## Followed-dataset colour updates

Changing the followed dataset updates only its palette index. Its scan-wide positions are allocated when
membership or palette positions change. Each pattern controller caches the scan's small style table and
updates only its measured colour for a new dataset; changing structure positions, membership, scheme or
experiment invalidates that cache. The general palette allocators advance their free-position cursors and
use indexed occupancy rather than restarting a linear membership search for each item. This removes the
scan-wide palette rebuild triggered by Adaptive, timed and display-waiting follow updates, and the same
quadratic allocation during initial project setup. Colour order and held-position rules are unchanged.


## Incremental scan-view ranges

Reading a batch extends the axis and intensity ranges from each pattern's cached extrema. A pattern's generation,
axis, exclusions, intensity scale and background-subtraction settings determine whether its extrema are reusable.
Unchanged patterns are not rescanned as later files arrive. File-index row positions, labels and stacked placement
stay fixed while loading; extracted-value ordering is resolved when every file has been read. Rendering keeps its
existing per-pattern reductions and pixel-sized map image. This removes repeated full-data range scans during
Map/Stacked loading without changing their raw-data retention policy.


Catch-up retains a drawing queue only while Pattern, Stacked or Map can display it. Hiding those views discards
their queued presentation; Evolution still receives every result row. Manually choosing a dataset stops Follow
both during fitting and while a completed fit's visible queue is draining.


## Visible scan label objects only

A native selector exposes only the dataset indices whose row labels fit on screen. Map and Stacked instantiate
that compact list; a hidden view creates no row-label objects. The boolean selection mask remains available
for width calculation. Hidden legends instantiate no entries and defer their native refresh until shown.
The original full-count row-label Repeater created a dependency on the selected dataset in every hidden label;
the owner's Adaptive sample showed those scan-chart bindings and legend resets consuming the GUI thread.
Initial project assignment used that same path. Label choice, spacing and the current dataset's label follow
the existing native placement rules; only instantiated labels change.


## Amendment, 2026-11: two results files

A series of joint fits (ADR-0088) fits each point jointly over several experiments. Its results are two files:

1. `analysis/results.csv`, one row per point: `point` (the text the patterns' `*` matched), the joint fit's reduced χ²,
   success and iterations, the extract rules' values, each structure parameter's value and `.uncertainty`, the fit
   conditions, then structure-level derived values.
2. `analysis/results_experiments.csv`, one row per point and experiment: `point`, `experiment` (the datablock name),
   `file_path`, that experiment's own reduced χ², then each experiment parameter by its name without the datablock
   (`instrument_profile.broad_gauss_sigma_2`, `linked_structure.ncaf.scale`), followers of a constraint included, then
   experiment-level derived values. A cell of a parameter an experiment does not have is empty.

The two are joined by `point`. A point's experiment rows are written before its `results.csv` row, so a point is done
when it has a `results.csv` row; experiment rows of a point without one are a torn tail. A scan of one experiment writes
`results.csv` as before, with derived values after the condition columns, and no second file. Every reader (the results
index, the live index, Reset, Undo, Continue, Save Patterns, `edi fit`, the report) reads both by the same rule: both headers crysta's,
every `results.csv` point having all its experiment rows, a cut last row left out. A run that ends while it writes
leaves such a row: one without its line break, whatever its cells look like, or with too few cells. crysta gives edi the
test, so both decide alike. Its point counts as not fitted, the fit results say that the row is incomplete
while the fit button reads Continue, and Continue fits it. One rule counts a point as done, in crysta and in edi: it has a
whole results row, or the skip notes of all its files and neither the cut row nor a cut note is its own. A refused point
whose note was lost says that the run ended before the reason was written, and the status bar does not name the notes
when a reason is missing. Any other damage refuses the file. A live point event carries both files'
row offsets, so each new row is read from the end of its file. Reset fits sets both files aside together and has no Undo
(ADR-0149).

The scale gate extends to a series: a seeded series of 100 points × 5 patterns (the five WISH banks of the NCAF
example), run on the producer path the app uses, with peak memory after point 100 within 10 % of the peak after point
10, the median time per point over points 91 to 100 within 1.2 times the median over points 11 to 20, and no
GUI-thread stall over 100 ms while the app shows the run. A series of 1,000 points × 100 patterns waits for real
example data. Views draw from per-pattern summaries (ADR-0089).

## Amendment, 2026-11: every fit writes the results files

A single fit and a Joint fit of experiments write the same two files as a record of themselves: one `results.csv` row
for the fit, its `point` cell `fit`, and one `results_experiments.csv` row per experiment, whose `file_path` is the
experiment's own `.edi` file. An independent fit of several experiments (ADR-0081) is one such record too: the row
`fit` holds the run's pooled figures, and each experiment has its own row in the second file. The record is never read
back: the fitted values are the model in the `.edi` files. The scan readers treat such a record as no results, and a
scan fit removes it before it starts. A dry run, from `edi fit` or Python, writes the record into its scratch folder,
as it writes a scan's results.

The fit writes its record once, and no save changes its results, whatever was edited since; a save can change only its
form ([ADR-0152](0152-a-finished-fit-is-judged-on-its-values.md) point 5). Its values are rounded to their
uncertainties. Its agreement factors are of the values before that, so their last digits can differ from the ones a save
calculates from the rounded values (ADR-0052). The fit commands write it after their save, from the values they saved, so
`edi fit` writes the same tables as `crysta fit`.

The files are always the last fit the project took (2026-12-20): a fit that is stopped, refused or made out of date by an
edit leaves them, and a staged fit writes those of its accepted fit only, never of a stage it tried and dropped. The fit
commands save the project first and write the record after it, so a save that is refused changes no file. The rows of a
scan are its resume point and are kept as each dataset ends, whatever happens to the save after them.

## Amendment, 2026-12: a scan is one experiment (ADR-0134)

A scan, and a series of joint fits, is one experiment whose datasets are its files or runs: one row in the Experiments
table with ×N, its datasets listed in the Datasets group, and a dataset selector above the chart in place of the point
selector. A series with several banks keeps its bank selector.
