# Opening, saving and exporting projects

A project is one folder: `project.edi`, `structures/`, `experiments/`, `analysis/` and `reports/`. Every part of edi
opens the same folder, and every part can hand it on as one `.zip` file that the others open again. `project.edi`
holds the project's name and details and the order of its experiments, so a project opens with its experiments as
you arranged them.

## In the desktop app

- **Load project ▾** on the Project page has **Open project folder…** and **Open project zip…** (a `.zip` or a NeXus
  `.h5`), then lets you choose it. You can also drop a project folder, a `project.edi` or a `.zip` onto the window.
- The same menu imports the project of another program: cryspy, FullProf, GSAS-II, GSAS, MAUD, TOPAS and Jana.
  A FullProf X-ray pattern in Bragg-Brentano geometry with a sample displacement (`SyCos`) and a cryspy pattern with a
  polarization correction (`_setup_K` not 0) are refused, with the reason.
- After a crash, the app offers the last copy of a project that was never saved. A copy is kept from 3 seconds after
  an edit.
- A project opened from a `.zip` works from a temporary unpacked copy, and **Save** writes the `.zip` again. If the
  `.zip` sits somewhere you cannot write, or the project is a bundled example, **Save** asks where to keep it instead.
  Its reports come along.
- A `.zip` can also hold files beside the project's folder, a `README.txt` for example. edi then names them when it opens
  the project, and **Save** asks before it writes that `.zip`, as they would be lost: **Save as…** with another name
  keeps the `.zip` as it is, **Overwrite** removes them. The web app does not save into such a `.zip`.
- If another program changed the project's files since you opened or last saved the project (you edited one by hand, or
  ran a fit on the same folder in a terminal), **Save** names them and asks: **Save as…** keeps both, **Overwrite** saves
  the project as you see it over them, **Cancel** changes nothing. To take the other changes over, open the project again.
- Comments in the structure, experiment and analysis files, and items edi does not read, such as a misspelt setting, are not
  kept when edi saves the project. A message names them with their lines when the project opens.
- Right after a project opens, its pages are prepared one after another; the status bar shows how many are ready, and a
  page's button in the top bar becomes available once its page is ready.
- If the project has unsaved changes when you open another project, create one or quit, edi asks whether to save them.
- **Save project as ▾** lists the formats, **As project folder…**, **As project zip…** and **As NeXus file…**, with
  the tick box **Stay in this project** (save a copy) under them, then asks where. A project saved as a zip archive or a NeXus file keeps that
  file as its location, and later saves rewrite it. A copy is written as the project stands now, and you keep working where you were.
  In the desktop app, a zip archive or NeXus file with the same name is replaced only after you confirm it, and the earlier file goes
  to the system's trash. **Save project as** never replaces a folder: choose a name that does not exist yet.
- A NeXus file (**As NeXus file…** in the Save project as menu) holds the project folder's files unchanged (in
  `/entry/edi_project`), opens like a `.zip`, and other programs that read NeXus can plot its data. The edi command
  line, Python and the web app open and save it too.

## In the web app

- **Load project ▾** has **Open project folder…** and **Open project zip…** (a `.zip` or a NeXus `.h5`), then
  your browser asks which.
- In **Chrome and Edge** the project stays where it is on your computer: **Save** writes the folder, the `.zip` or the
  `.h5` back. **Save project as…** asks for a folder, a `.zip` or a `.h5` on your computer, as the desktop app does:
  choose the folder in which the new project folder is created; a name already taken there is refused. **Create
  project** asks for its Location the same way, with **Choose…** next to the field. A folder that is not available
  yet, such as a cloud folder (OneDrive, for example) still syncing, is refused with a message: wait until it is
  available, or choose another folder.
- In **Firefox and Safari**, and for an example or a new project in any browser, the project is kept in your browser
  and its Location reads *In this browser only*. **Save** writes it there; the first time, edi reminds you that the
  browser may clear it. **Save project as…** can only save a copy as a `.zip` or a `.h5`: the browser downloads it
  with the name the project came with. Downloads go to the browser's downloads folder; to replace the original file,
  set the browser to ask where to save downloads and choose that file.
- A **private window** may keep nothing for edi: the project is then only in that tab, Save says so, and **Save
  project as…** is the way to keep it.
- **Recent projects** lists the projects your browser keeps and, after a reload or a closed tab, offers **Continue
  where you left off** with the changes you had not saved.
- A browser can clear what it keeps: when you clear its site data, and Safari after about a week without a visit. Use
  **Save project as…** to keep a project on your computer.
- The web app runs in one browser tab at a time, so two tabs never change the same projects. Another tab says
  *EasyDiffraction is open in another tab*: close the first one, then press **Try again**.

## On the command line

```sh
python -m edi calc project.zip --output kept-project   # calculate, keep the result in a folder
python -m edi fit path/to/project/project.edi          # a project.edi opens its folder
python -m edi export path/to/project -o project.zip
```

When another program changed the project's files while `fit` ran, the project is left as it is and the message names
them. The fit is not lost: the fitted project is saved in a new folder beside the project, named after it with
`-fitted`. Add `--overwrite` to save over the changed files instead.

`fit` and `calc` take a folder, a `project.edi`, a `.zip` or a NeXus `.h5`. A command never changes a `.zip` it was
given: without `--output` nothing is written back. A `.h5` is different: `python -m edi fit project.h5` without
`--output` or `--dry` saves a successful fit back into that file. `python -m edi calc` of a powder `.h5` project
needs `--output DIR` or `--dry`. `calc` writes only a powder's calculated pattern: a single crystal's calculated
intensities are reported and no file is written for it, and `--output DIR` is created only when there is a pattern to
keep. `--output` must name a folder that does not exist yet: a command refuses an existing file, archive or folder,
empty or not, so choose a new folder for each run. The folder appears only when the run ends. A fit's folder then holds
the project as saved before the fit and whatever the fit saved since: a cancelled sequential fit keeps its finished
files there, and `python -m edi fit FOLDER` resumes it. A calc that fails leaves no folder. The copy is saved as edi saves any project, with the calculated pattern added: as with Save, a value
without an s.u. keeps the digits you gave it. The standalone `edi fit` runs dry on a `.zip` or `.h5` given without `--output`.

```sh
python -m edi fit project.h5 --output fitted-project   # keep project.h5 as it was
python -m edi fit project.h5 --dry                     # a trial fit that writes nothing
python -m edi calc project.h5 --output calculated      # keep project.h5 as it was
python -m edi calc project.h5 --dry                    # calculate without writing
```

## In Python

```python
import edi

project = edi.Project.load('project.zip')   # or the folder, or its project.edi
project.location                            # the .zip's path: where save() writes
project.save()                              # rewrites project.zip
project.save_as('kept-project')             # the project is in this folder from now on
project.save_as('kept.h5')                  # a NeXus file (or kept.zip, a zip); save() rewrites it from now on
project.export_zip('handed-on.zip')
```

`save_as` and `export_zip` write only to a name that does not exist yet, so a script or notebook that saves to a fixed
name stops there with an error when you run it a second time. Give it a new name for each run, or first rename the
earlier folder or file, or delete it if you need nothing in it. `save()` is for the open project: it writes to
`project.location`, which after `load` is the project you loaded.

`save()` stops with an `edi.IoError` that names the files, and writes nothing, when another program changed the project
since it was loaded or last saved, or when the `.zip` holds files beside the project. `save_as` with another name keeps
both; `project.save(overwrite=True)` saves over them.

## Exporting to other programs

The **Save project as ▾** menu's **As cryspy…**, **As FullProf…**, **As GSAS-II…**, **As MAUD…**, **As Jana2020…** and
**As TOPAS…** (desktop app),
`project.export(program, directory, fixed=False)` in Python and `export PROGRAM PROJECT DIRECTORY [--fixed]` on both
command lines write a copy of the project as that program's own job, in a new folder (`<project>-<program>` in the
app). The app's menu lists the kinds of file beside each program. The open project does not change. Free values stay
free in the job, a value that follows another follows it there too, and `--fixed` writes everything fixed.

```sh
python -m edi export GSAS-II path/to/project lbco-gsas-ii
python -m edi export TOPAS path/to/project lbco-topas --fixed
```

The table lists the four programs added in 26.21; cryspy and FullProf are exported the same way.

| Program | Writes | Takes | Refuses, for example |
|---|---|---|---|
| GSAS-II | `project.gpx` | constant-wavelength neutron and X-ray, time-of-flight neutron; several phases and patterns; a magnetic structure on constant-wavelength neutrons, as GSAS-II's nuclear and magnetic phase pair | other peak shapes than the TCH pseudo-Voigt (CW) or Jorgensen–Von Dreele (TOF); anisotropic size or strain; free line-segment background heights; single-crystal data |
| MAUD | `project.par`, with the pattern's points inside | constant-wavelength X-ray; several phases in one pattern | several patterns; neutrons and time of flight; peak asymmetry; Uij; a polarised tube; a fixed scale whose cell is free; a doublet with size or strain broadening; single-crystal data |
| Jana2020 | `project.m50`, `.m40`, `.m41` and `.m90` | constant-wavelength neutron; one phase and one pattern, with a free scale | a fixed scale and `--fixed`; X-rays and time of flight; several phases; excluded regions; peak asymmetry; constraints other than an equal U<sub>iso</sub>; rhombohedral axes, origin 1 of a group with two origins, and a monoclinic unique axis other than b; free line-segment background heights; single-crystal data |
| TOPAS | `project.inp`, one `.xye` per pattern | constant-wavelength neutron and X-ray; several phases and patterns | time of flight; other peak shapes than the TCH pseudo-Voigt; magnetic structures; anisotropic size or strain; a free wavelength; single-crystal data |

Anything a program cannot hold is refused by name before a file is written. Each export adds `export_notes.txt`: what
was converted, what the program calculates differently, and what was not checked. A fitted project also gets
`fit_results.txt` with the fit's values and s.u.s. GSAS-II's and MAUD's files are checked with those programs
themselves. TOPAS has not run the job edi writes: its statements are checked, and the peak and scale laws behind them
against the rietx engine. Jana2020 has not run a job either: its profile and scale are unchecked. Its scale is written
as 1, so fit the scale first, alone. The job has no `project.m95`, where Jana keeps the raw data it imports: `.m90`
holds the points to fit, and whether Jana2020 asks for the `.m95` is unchecked too.

### An example

The La₀.₅Ba₀.₅CoO₃ example goes to TOPAS as it is, with one command:

```sh
python -m edi export TOPAS docs/user/cli/pd-neut-cwl_lbco-hrpt/project lbco-topas
```

`lbco-topas` then holds `project.inp`, `hrpt.xye` and `export_notes.txt`. GSAS-II refuses the same project and says what
to change:

```text
edi export: GSAS-II export: hrpt: GSAS-II cannot fit a line-segment background; fix its heights, or export with --fixed
```

`--fixed` fixes every other value as well. To keep them free, fix only the background heights, here in Python on the
loaded project, which leaves the saved one as it is:

```python
import edi

project = edi.Project.load('docs/user/cli/pd-neut-cwl_lbco-hrpt/project')
background = project.experiments['hrpt'].background
background[0].intensity.free = False
background[1].intensity.free = False
background[2].intensity.free = False
background[3].intensity.free = False
background[4].intensity.free = False
project.export('GSAS-II', 'lbco-gsas-ii')
```

Other refusals are settled the same way. What the message names is fixed, removed or changed in the project, and the
export is run again. A refusal of the radiation, such as neutrons for MAUD, has no such change: choose another program.

Read `export_notes.txt` next, then open the job in the other program and calculate once before fitting.

## Saving a pattern or a structure

Beside **Save image** on a pattern chart, **Save data as CSV** writes the measured and calculated pattern of the shown
dataset; for a scan it offers this dataset or all datasets. On the structure view, **Save structure as CIF** writes the
shown structure. The desktop app asks where to save the file; the web app downloads it.

## Undo and Redo

**Undo** and **Redo**, at the top of the window, take back and bring back your last edits, up to 20 of them. They
act on every edit of the project, not only on fits, and the tip of each button names the change it acts on.

- **A fit is one step.** Undo puts back the values from before it, and Redo brings its result back without fitting
  again. Neither works while a fit runs.
- **After a project is opened,** its last fit is the one step that can be undone. Undo then brings back the values and their
  uncertainties from before the fit. The **Free** boxes and the relations stay as they are, because the project file
  does not keep the earlier ones.
- **Saving is no step** and keeps the steps you have. Undoing back to the saved state clears the mark of unsaved
  changes.
- **Loading measured data into an experiment that had none** can be undone. Redo reads the file again, so the
  file must still be there, unchanged.
- **Measured data and a scan's results are not kept a second time.** Loading data over the data of an experiment,
  removing an experiment or a dataset that has data, fitting a scan again over its results and **Reset** cannot
  be undone. The app asks before each of them, and **Cancel** changes nothing. Earlier edits can still be undone,
  except for what belonged to the removed data or results.
- **In a scan,** Undo and Redo act on the template, whichever dataset is shown. They never change the results of
  the fitted datasets.

## What a save writes

Values are rounded when they are saved: each value with an uncertainty to the uncertainty's last digit, the
uncertainty with two digits (or by the IUCr rule, if the project says so). A value without an uncertainty keeps the
digits you gave it, and one that edi works out, or that you set with a slider, has six significant digits. After a save
the open project holds exactly the saved values, and its calculated pattern and R factors are recalculated from them, so
what you see, what the file holds and what a reopened project shows agree.

An older version of edi may not open a project that a newer one saved. Keep a copy of a project you still need there.
