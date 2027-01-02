# Complete-project loading

How a whole project is loaded in Python: its structures, experiments, measured data, excluded regions, peak cutoff,
instrument values and the choice of free parameters come in with **one call**, and a project that loads is ready
for a calculation or a fit.

Projects from cryspy, FullProf, GSAS-II, GSAS (`.EXP`), MAUD (`.par`), TOPAS (`.inp`), Jana2006 and Jana2020 load
through the same call; the user guide's data formats page describes them.

## The one loader

`edi.Project.load(dir)` loads the project folder. It returns a complete project or raises `edi.IoError`, which
names the file at fault. It never returns a project that is only partly filled. What an experiment's file holds
says what the experiment is for:

- a **`_data` loop** with the measured points: the experiment can be **fitted**. The loop must have rows and all
  the required columns, and every value must be a finite number; a point whose sigma is zero or practically zero
  counts as not measured and is left out of the fit;
- **`_data_range.<axis>_min/_max/_step`** values: the experiment is for a **calculation** only. The pattern is
  calculated on that grid, nothing is measured, and a fit of it is refused;
- **neither, or both**, is an error when the project loads. So is a project with no experiments at all, and a
  linked structure that names no structure of the project.

A project may hold several structures, one `structures/<name>.edi` file each; an experiment's
`_linked_structure` loop names the ones its pattern sums, each with its own scale.

Once a project with measured data has loaded, a fit cannot fail because of the data, and
`project.analysis.fit()` needs no arguments.

```python
import edi

project = edi.Project.load('path/to/ncaf')   # everything, or IoError
outcome = project.analysis.fit()             # the fit the project's _fitting_mode.type declares
print(outcome.rwp, outcome.reduced_chi_square)
```

`project.analysis.fit()` reads the fitting mode the project declares and runs that fit. Do not choose between
`fit()` and `fit_joint()` yourself: a project that declares a scan would then be fitted once, on its template,
instead of over the scan.

## Fitting modes

`_fitting_mode.type` in `analysis/analysis.edi` says which fit runs. Only the four values below exist: any other
is refused when the project loads and when the property is set.

| value | behaviour |
| --- | --- |
| `single` | one experiment, one fit |
| `joint` | several experiments, such as the banks of one measurement, in one fit |
| `sequential` | the files of a scan one after another, each starting from the values the fit before it ended at |
| `independent` | the files of a scan one after another, each starting from the same values |

The two scan modes differ in where each fit starts. Each fits every data file in the folder
`_sequential_fit.data_dir` names with the one template experiment, and writes one row per file to
`analysis/results.csv`. With a declared scan, `joint` fits all the scan's patterns as one fit
([Shared parameters and the joint fit of a scan](shared-parameters-and-the-parametric-fit.md)).

## Minimization conditions

The `_minimizer` category in `analysis/analysis.edi` holds the settings of the minimizer. Every fit uses them:
a single fit, a joint fit and each file's fit in a scan. The command line has no option for any of them.

| Tag | Values | Absent |
| --- | --- | --- |
| `_minimizer.descent` | the descent strategy: `fast_descent` (Fast descent); `ladder` (Ladder); or `combined` (Combined), which in a single or joint fit runs fast descent and the ladder briefly from the start and continues with the lower χ², and fits a point that starts from the point before it, in a sequential fit of one experiment, with fast descent alone; an older file naming `auto`, `fast_descent_and_ladder` or `multistart_prune` loads as `combined` and is saved as `combined`, and one naming a retired linear-snap descent loads as `fast_descent` with a warning | `fast_descent` |
| `_minimizer.chi_square_tolerance` | a positive number: the relative chi-square improvement below which the fit has converged | `1e-4` |
| `_minimizer.max_iterations` | a positive whole number: the most iterations a fit may take; twice as many where it starts twice for small magnetic moments (below) | `50` |
| `_minimizer.stop_rules` | what ends a fit as converged, one rule or both: `chi_square_change` (the tolerance above) and `shift_su`, every free parameter's last shift and the shift of a full undamped step below `shift_tolerance` times its s.u. on two iterations in a row; the fit stops at the first rule met. An older file's single `_minimizer.stop_rule` is still read, `shift_su` as both rules | both rules |
| `_minimizer.shift_tolerance` | a positive number: the Shift/s.u. value | `0.1` |
| `_minimizer.moments_near_zero` | `try_exact_zero`: late in a fit, free magnetic moments are tried at exactly zero and kept there when χ² is lower; `keep_free`: never | `keep_free` |

```text
_minimizer.descent fast_descent
_minimizer.chi_square_tolerance 1e-4
_minimizer.max_iterations 1000
```

A descent the table does not list is refused when the project loads, and the message lists the names that exist.

Free magnetic moments too small for the data to tell from zero start at about 1 μB, as a fit could not leave such small
values. The fit also runs from your own values and keeps the lower end. Where that is the one from the larger moments,
the fit results name both values under **Starting values adjusted**. The iterations shown count both runs, so they can
pass the limit above.

A tolerance or a number of iterations that is not positive is refused too. Saving writes back the settings the
project declares, and only those.

A scan (`sequential` or `independent`) records the settings each file was fitted with in
`analysis/results-provenance.csv`. It has one row per `analysis/results.csv` row, in the same
order, with the columns `file_path`, `descent`, `chi_square_tolerance` and `max_iterations`.
You can change a setting and go on with a scan:
the new rows record the new settings and the earlier rows keep theirs.

The scan summary counts the failed files. Look up which files failed in `analysis/results.csv`. The command can
end with status 0 although files were skipped or nothing new was fitted, so a script reads the summary.

## The result of the last fit

`analysis/analysis.edi` keeps the result of the last fit: `_fit_result` holds the figures of the whole fit, and the
`_fit_result_bank` loop has one row for every experiment that took part, those with nothing free included:

| Tag | Meaning |
| --- | --- |
| `_fit_result_bank.experiment_id` | the experiment |
| `_fit_result_bank.n_data_points` | how many of its points the fit used |
| `_fit_result_bank.prof_wr_factor`, `.prof_r_factor`, `.prof_wr_expected`, `.prof_cr_factor`, `.prof_cwr_factor` | its R factors, as fractions |
| `_fit_result_bank.chi_square` | its χ² |
| `_fit_result_bank.exit_reason` | how its own fit ended, where each experiment was fitted alone |
| `_fit_result_bank.points_digest` | a checksum of the measured points the fit used, 16 hexadecimal digits |
| `_fit_result_bank.dataset_weight` | its weight in the fit |

By the last two edi knows whether the result still belongs to the project. If you exclude other points or change the
weight in a joint fit, the result reads **Outdated**, also after the project was saved and opened again, and a save
leaves its figures as the fit gave them. Do not write these two by hand: the next fit does.

An older file has no such columns. It opens as before and the result is not called Outdated for it, but edi cannot know
which points it was of. A save therefore leaves its figures alone and does not add the columns; the next fit writes them.

## The embedded `_data` loop

The measured pattern is inside each experiment's file, as a `loop_` of the `_data` category:

| Tag | Meaning |
| --- | --- |
| `_data.two_theta` or `_data.time_of_flight` | the x value: 2θ in degrees at constant wavelength, the time of flight in µs |
| `_data.intensity_meas` | the measured intensity |
| `_data.intensity_meas_su` | its standard uncertainty (σ) |

The rules for the loop:

- **Columns are found by their names, never by their order.** A file may list them in any order, for example
  `(time_of_flight, id, intensity_meas, intensity_meas_su)`.
- **All three required columns must be in one loop.** A missing or misspelled column is an error that names the
  column, never a project "without data". `_data` columns split over two loops are refused, because the values
  of one point belong together.
- **Other `_data.*` columns are allowed and ignored.** `_data.id` is the number of the row, not a measurement.
- **An empty loop is refused.** A loop with a header and no rows would give a fit of no points that looks
  successful.
- **A σ of zero or practically zero marks a point that was not measured.** The point is left out of the fit,
  with a message. A negative σ, or a σ column that is the same, zero or tiny in every row, gives way to √y.
- **An intensity of exactly 65535 or 4294967295 is a detector's mask value,** written at masked and saturated
  points. The point is left out of the fit, whatever its σ, with a message.
- **Numbers are read the same on every computer.** The decimal sign is a point whatever the language settings
  are, and every value must be one complete, finite number.

## Running a fit

`python -m edi fit` does all of this from the command line: give it a project folder, and it loads the project,
fits it and reports:

```bash
python -m edi fit <project-dir>
python -m edi fit <project-dir> --verbosity full
python -m edi fit <project-dir> --report machine
```

`--verbosity` says how much is reported (`off` / `compact` / `full`; `full` adds the R factors of each bank,
every iteration and the table of fitted parameters with start, value ± s.u. and % change).
`--report` says in which form: `human` (the default) is for reading, `machine` is a versioned list of
`key=value` lines for scripts.

[`examples/fit_ncaf.py`](https://github.com/enhantica/edi/blob/main/examples/fit_ncaf.py) is a short
example of the same in Python.

Every number printed comes from the fit itself; nothing is computed again for the report.
