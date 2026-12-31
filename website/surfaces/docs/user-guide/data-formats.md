---
icon: fa5/file-code
---

# Data formats

EasyDiffraction keeps a saved analysis as an **Edi project**. It reads crystal structures and experiments from **CIF**, imports measured patterns from plain text and NeXus files, and exports reports as readable documents. Use the complete project to continue an analysis; use the other formats to bring data in or to share a result.

## Edi and CIF

**Edi** is EasyDiffraction's own format for saved project state, written with a `.edi` suffix. It uses CIF-like syntax — named data items, data blocks and `loop_` tables. Most of its keys match the IUCr CIF names, and it adds EasyDiffraction-owned keys where no official CIF key is defined, which happens most often for experiment settings.

**CIF** (Crystallographic Information File) is the crystallographic exchange format maintained by the [International Union of Crystallography](https://www.iucr.org/resources/cif). It is human-readable, and its dictionaries define the meaning of each name: **coreCIF** covers common crystallographic quantities, **pdCIF** covers powder diffraction, and **magCIF** covers magnetic structures. EasyDiffraction follows these names for CIF import and report output where they fit.

In short, Edi round-trips the whole project — structures, experiments, data, analysis settings and results — while CIF is the standard way to exchange a single crystal structure or to export a strict report. The [Parameters](parameters.md) section lists the Python path, Edi key and CIF key side by side.

## In a project, only Edi

A saved project folder contains only `.edi` files:

```text
project/
├── project.edi
├── structures/
├── experiments/
├── analysis/
└── reports/
```

`project.edi` carries the project-level information; the other folders hold the structures, experiments and fitting settings, and the reports when you ask for them. The folder can be packaged as a `.zip` archive or saved as one NeXus (HDF5) `.h5` file, which holds the same files beside a NeXus description of the data. The desktop and web apps and Python save and open all three, and both command lines accept a project folder, its `project.edi`, a `.zip` or a `.h5` file.

You can still bring in data from other formats for convenience — a crystal structure or an experiment from CIF, and measured points from a text or NeXus file — but EasyDiffraction writes everything back as `.edi` when it saves. If a folder holds both `lbco.edi` and `lbco.cif`, the `.edi` file is read and a warning names the `.cif` one, so a saved project never keeps CIF files.

| Format | What you use it for |
| --- | --- |
| Edi project | Reopen and continue the analysis with its structures, experiments, data, settings and results |
| Structure from CIF or `.edi` | Import one crystal structure into the project, for convenience |
| Experiment from CIF or `.edi` | Import one experiment with its settings and any stored data, for convenience |
| Measured-pattern text file | Supply observations to an experiment, for convenience |
| [GSAS data file](#gsas) | Supply one pattern, or one per detector bank, to an experiment |
| NeXus or HDF5 pattern (`.nxs`, `.nx5`, `.h5`, `.hdf5`) | Supply one pattern, one per bank, or a series of patterns to an experiment |
| HTML, PDF or CIF report | Export a readable account of the analysis to share |

A structure imported from CIF is a starting point. It still needs an experiment, instrument settings and measured data or a calculation range before it describes a complete analysis.

## Format comparison

### Scientific journals

A paper reports a crystal structure in tables. For La₀.₅Ba₀.₅CoO₃ they read:

**Table 1.** Crystallographic data.

| Space group | a (Å) | b (Å) | c (Å) | α (°) | β (°) | γ (°) |
| --- | --- | --- | --- | --- | --- | --- |
| P m -3 m | 3.8909 | 3.8909 | 3.8909 | 90 | 90 | 90 |

**Table 2.** Atomic coordinates, occupancies and isotropic displacements.

| Atom | x | y | z | Occupancy | B<sub>iso</sub> (Å²) |
| --- | --- | --- | --- | --- | --- |
| La | 0 | 0 | 0 | 0.5 | 0.4958 |
| Ba | 0 | 0 | 0 | 0.5 | 0.4943 |
| Co | 0.5 | 0.5 | 0.5 | 1.0 | 0.2567 |
| O | 0 | 0.5 | 0.5 | 1.0 | 1.4041 |

### Edi and CIF

Edi and CIF share the same readable, line-based layout. The same structure as it appears in a `.edi` or CIF file:

```edi
data_lbco

_space_group.name_h_m "P m -3 m"
_space_group.coord_system_code 1

_cell.length_a 3.8909
_cell.length_b 3.8909
_cell.length_c 3.8909
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90

loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
La La 0   0   0   0.5 0.4958
Ba Ba 0   0   0   0.5 0.4943
Co Co 0.5 0.5 0.5 1.0 0.2567
O  O   0   0.5 0.5 1.0 1.4041
```

The unit-cell parameters are grouped under the `_cell` category and the atom positions under `_atom_site`. The `loop_` keyword introduces a table whose rows follow the listed names.

### JSON

JSON suits structured data in programming, but for crystallographic data it is more verbose than the CIF-style layout:

```json
{
  "lbco": {
    "space_group": { "name_h_m": "P m -3 m", "coord_system_code": 1 },
    "cell": {
      "length_a": 3.8909, "length_b": 3.8909, "length_c": 3.8909,
      "angle_alpha": 90, "angle_beta": 90, "angle_gamma": 90
    },
    "atom_site": [
      { "id": "La", "type_symbol": "La", "fract_x": 0,   "fract_y": 0,   "fract_z": 0,   "occupancy": 0.5, "adp_iso": 0.4958 },
      { "id": "Ba", "type_symbol": "Ba", "fract_x": 0,   "fract_y": 0,   "fract_z": 0,   "occupancy": 0.5, "adp_iso": 0.4943 },
      { "id": "Co", "type_symbol": "Co", "fract_x": 0.5, "fract_y": 0.5, "fract_z": 0.5, "occupancy": 1.0, "adp_iso": 0.2567 },
      { "id": "O",  "type_symbol": "O",  "fract_x": 0,   "fract_y": 0.5, "fract_z": 0.5, "occupancy": 1.0, "adp_iso": 1.4041 }
    ]
  }
}
```

## Projects from other programs {#other-programs}

On the Project page, **Project > Load project** lists **Import cryspy...**, **Import FullProf...**,
**Import GSAS-II...**, **Import GSAS...**, **Import MAUD...**, **Import TOPAS...** and **Import Jana...** under *Import from another
program*. In the web app, choose a FullProf `.pcr` file together with the data files it names: the browser gives the app only the files you choose. Import GSAS, MAUD and TOPAS projects in the desktop app or in Python, then open the saved EasyDiffraction project in the web app. The import creates a new, unsaved
project named after the file. Its description says where it came from. Save it with **Save project
as**. The original files are not changed. If the open project has unsaved changes, you are asked
to save them first. When the source uses something EasyDiffraction does not have, the import stops
and names it. Where EasyDiffraction calculates an item differently from the source program, the
import says so in a warning. Each program's design record lists what is not supported.
Python's `edi.Project.load` and both command lines read the same `.rcif`, `.pcr`, `.EXP`, `.par`, `.inp` and `.gpx` files through the same
importers; there too the imported project is saved only when you save it, as the FullProf example below shows.

### cryspy

Select the project's `.rcif` file. EasyDiffraction reads unpolarised constant-wavelength neutron
powder projects with isotropic atoms: the cell, space group and atoms, the wavelength, zero offset,
peak widths and asymmetry, background points, phase scale, range, excluded regions and measured
data. Values written with a bracket, such as `8.4793(1)`, become free parameters. cryspy's own
calculated output in the file is not read.

### FullProf

Select the `.pcr` file. Keep the files it names beside it, with the file names FullProf expects: the measured powder
data, a single-crystal `.int`, any instrument resolution file, and the `.hkl` reflection or intensity file of each phase
that uses one (`<pcr name><phase>.hkl`, or `<pcr name><phase>_<pattern>.hkl` in a file of several patterns). The import
reads single- and multi-pattern files for supported X-ray and neutron powder models and neutron single-crystal
experiments, in the XYDATA, stepped, ILL, GSAS ALT and ISIS RALF/FXYE data formats. An INT file can hold several
reflection datasets with their own wavelength or scale. Compatible commensurate magnetic phases become EasyDiffraction
magnetic structures. FullProf codewords become free parameters and constraints.

- **Profile matching (`Jbt=2`)** becomes a Le Bail structure, with its atoms when it has any; a magnetic one written by
  EasyDiffraction imports back with its magnetic group and reflection file (`Irf=1`). An intensity file of a `Jbt=2`
  phase (`Irf=2`) is not read, so its intensities start again.
- **Profile matching with constant relative intensities (`Jbt=3`)** is read for a constant-wavelength neutron powder
  pattern with `Ilo=0`, and needs its intensity file (`Irf=2`). It becomes a Pawley structure whose intensities are all
  held. Each held value is the file's intensity divided by the reflection's multiplicity and the Lorentz factor at the
  starting cell, so it is an F², comparable with the **Reflections** table and the Python API rather than with the
  numbers in the `.hkl` file. Held intensities have no s.u. The phase scale keeps its FullProf codeword and can be
  fitted when that codeword frees it. Any other `Jbt=3` pattern
  is refused with the reason.
- **Symmetry-mode phases** in an orthogonal cell (all angles 90°) become structures with displacive and magnetic mode
  families, the atoms at their reference positions: `Jbt=-6` with `Isy=2` reads nuclear and magnetic modes (`V_MODES`,
  `A_MODES`, `M_MODES`, `MA_MODES`), its group and parent from FullProf's database, and a file in the classic
  single-pattern layout (not the multi-pattern layout, even with one dataset) reads `Jbt=6` with `Isy=0` as the
  displacive modes of a nuclear phase in its own space group. A mode phase in a cell that is not orthogonal is
  refused. See [Mode types](../application/structure/mode-types.md).
- **A series on several detector banks.** After importing and fitting one point, load the GSAS files of all the points
  together. Each goes to the experiment at its detector angle; files of a bank you did not import are named and left out.
  Then choose the sequential fit.
- **Patterns switched off in `NPATT`** are not read; a message names each one.
- **A separate magnetic phase (`Jbt=1` or `-1`, `Isy=-1`)** in a file of several patterns becomes a magnetic structure
  with the phase's `SYMM` and `MSYM` operators, when its propagation vectors are zero. A d-spacing limit (`DLIM`) in its
  title is not read; a message says so.
- **Peak widths per phase.** Each powder phase keeps its own fixed peak coefficients when they differ from the other
  phases of its pattern. Phases of one pattern with different peak profile families, or one coefficient refined
  separately in several phases, are refused, and need converting by hand.

For FullProf, in Python and on the command line:

```python
import easydiffraction as edi

project = edi.Project.load('input.pcr')
project.analysis.fit()
project.save_as('converted-project')
```

```sh
python -m edi fit input.pcr --output fitted-project   # fit and save the result in a new folder
edi fit input.pcr --output fitted-project
edi fit input.pcr --dry                               # a trial fit that writes nothing
```

`python -m edi fit --dry` needs a saved project: for a trial fit with the Python package, first convert the file once
(`python -m edi fit input.pcr --output converted-project`, or `save_as` in Python) and run
`python -m edi fit converted-project --dry`. The same holds for `.rcif` and `.gpx` files.

### GSAS

Select the `.EXP` file, with the data files it names beside it. The import reads version 6 projects, as GSAS with
EXPGUI writes them: nuclear phases with isotropic or anisotropic atoms, and constant-wavelength X-ray and neutron or
time-of-flight neutron powder histograms. Each phase becomes a structure and each histogram an experiment with its data,
instrument, profile, background and excluded regions. The refinement flags become free parameters. GSAS background
functions 1, 7 and 8 are read; the others, constraints, absorption and extinction stop the import, which names them.

### MAUD

Select the analysis's `.par` file, saved with its data. The import reads X-ray powder analyses: each phase with its
cell, space group and atoms, each data set with its instrument, the points MAUD fitted, the polynomial background, the
excluded regions and the isotropic Delft size and strain. Values MAUD refines become free parameters, and its
`#equalTo` ties become constraints. Texture, planar defects, several layers, anisotropic displacements and the other
models EasyDiffraction does not have stop the import, which names them.

### TOPAS

Select the `.inp` file, with the pattern file its `xdd` names beside it. The import reads the TOPAS keywords and macros of
one X-ray pattern refined with `TCHZ_Peak_Type`: the emission lines, `LP_Factor`, `Zero_Error`,
`Specimen_Displacement`, the `bkg` background, the phases and their sites, and the `CS_L`, `CS_G`, `Strain_L` and
`Strain_G` size and strain. Values TOPAS refines become free parameters, and a name used in several places becomes one
value. A preprocessor line, an equation, a fundamental-parameter model or any other keyword stops the import, which
names it.

### GSAS-II

Select the `.gpx` file. The import reads supported constant-wavelength neutron and X-ray powder
projects and time-of-flight neutron powder projects. Compatible paired nuclear and magnetic phases
from CW neutron projects become one EasyDiffraction structure.

### Export to cryspy

**Save project as > As cryspy...** writes a copy and leaves the open project as it is. Choose a
parent folder. EasyDiffraction creates a new `<project-name>-cryspy` folder with `project.rcif`,
which holds the structures, the experiments and their measured data. Free parameters are written
with their standard uncertainty in brackets, so cryspy refines them. `export_notes.txt` beside the
file says what was converted and what cryspy calculates differently. The export covers what the
cryspy import reads; anything else, such as another peak profile or anisotropic displacements, stops
the export and is named.

### Export to FullProf

**Save project as > As FullProf...** writes a copy and leaves the open project as it is. Choose a
parent folder. EasyDiffraction creates a new `<project-name>-fullprof` folder with `project.pcr`
and its powder `.dat` or single-crystal `.int` files. Powder simulations export their calculation
grid. The instrument parameters go into `project.pcr` with their fitted values. When the project
holds a fit, `fit_results.txt` beside it lists the fit's reduced chi-square and R factors and each
free parameter's value with its standard uncertainty, which a PCR has no place for. `export_notes.txt`
says what was converted and what FullProf calculates differently. A Le Bail
structure is written as a profile-matching phase (`Jbt=2`) with its atoms, which FullProf starts
from. A magnetic Le Bail structure is written without its atoms, with the reflections of its magnetic
group in a reflection file beside `project.pcr` and the group in comment lines. FullProf has no Pawley
mode, so a Pawley structure stops the export. The command
line writes the same copy, with every parameter fixed for a forward calculation
when `--fixed` is given:

```sh
edi export FullProf path/to/project path/to/fullprof-copy --fixed
```

### Export to GSAS-II

**Save project as > As GSAS-II...** writes a copy and leaves the open project as it is. Choose a parent folder.
EasyDiffraction creates a new `<project-name>-gsas-ii` folder with `project.gpx`, which GSAS-II opens as its own
project. The export takes constant-wavelength neutron and X-ray patterns and time-of-flight neutron patterns, with
several phases and patterns. Free parameters stay free, and a parameter that follows another through symmetry or a
constraint follows it in GSAS-II too; what GSAS-II cannot hold stops the export and is named, for example a line-segment
background with free heights, extinction or preferred orientation. `export_notes.txt` beside the file says what was
converted, what GSAS-II calculates differently and what was not checked, and `fit_results.txt` keeps the last fit's
values and uncertainties. The file is checked against GSAS-II revision `46b3d7b5`; another GSAS-II may read it
differently.

The same copy from Python and from the command line, here with every parameter fixed:

```python
project.export('GSAS-II', 'path/to/gsas-ii-copy', fixed=True)
```

```sh
edi export GSAS-II path/to/project path/to/gsas-ii-copy --fixed
```

## Importing a CIF {#cif-files}

A CIF file can bring in a structure or an experiment wherever a `.edi` file can. EasyDiffraction reads both CIF 1.1 and CIF 2.0, and goes by the names inside the file rather than by its suffix.

- A structure gives its cell, space group and atom sites, with their displacement parameters.
- An experiment gives its type, instrument, peak profile, background, excluded regions, linked structures and measured points. An experiment added to a project must link structures the project already holds.

Imported values start **fixed** unless they carry a standard uncertainty: a value written as `3.8909(1)` is read as free, while a bare `3.8909` is read as fixed. Free the remaining parameters you want to fit before fitting.

Every item in the file is either used, checked against what EasyDiffraction derives itself, reported as not read, or stops the import with an error that names it. Items that are not read come back as warnings beginning with `crysta.schema.cif_items_not_read`, each with a reason, so you can see exactly what was ignored.

A structure is read from the one block that gives a cell, and an experiment from the one block that gives experiment items and no cell. A file with several such blocks is refused. A magnetic CIF (`.mcif`) gives a magnetic structure; modulated structures and mmCIF files are not supported.

### Structure files {#structure-edi}

A saved structure — `.edi` or CIF — adds one crystal structure to the current project. It imports the structure model only; it does not open a complete project. The [:ed-structure: Structure](analysis-workflow/structure.md) stage shows the file contents.

### Experiment files {#experiment-edi}

A saved experiment — `.edi` or CIF — adds one experiment with its measurement settings and any stored data. Check its linked structures after import. A measured-data text file such as `.xye` instead supplies observations to an existing experiment. The [:ed-experiment: Experiment](analysis-workflow/experiment.md) stage shows the file contents.

## Measured-pattern text files

Powder observations can be supplied as plain text columns for `x`, intensity, and optionally the standard uncertainty of the intensity:

- For constant-wavelength data, `x` is 2θ in degrees.
- For time-of-flight data, `x` is time of flight in microseconds.
- A supplied uncertainty is used as the observation's standard uncertainty. Check it as carefully as the intensity.
- When the uncertainty is the same in every row, or zero or practically zero in every row, it was not measured. The square root of the intensity is used for the whole column.
- An uncertainty of zero, or practically zero beside those of the other points, says that a point was not measured: it is kept and left out of the fit. Practically zero is below 1/100 000 of what the file has at that intensity. Empty bins between bins with few counts are left out too, which makes weak parts of the pattern look stronger than they are: use wider bins.
- A message in the app, or a warning in Python, says what was done with a file's uncertainties when it is loaded. The message counts the points left out that have an intensity. The experiment keeps the number of all points left out, with the empty bins (no counts, no uncertainty), so it can be larger: **Not measured** beside **Points** in the app, `experiment.unmeasured_points` in Python, and the first line of a fit on the command line. A file of fewer than ten rows keeps equal uncertainties.

After loading, the measured data are stored in the experiment's `.edi` file. The project keeps the source filename as context but does not depend on that original text file to reopen the stored measurement. In the desktop app you can instead link the file, so the project reads it where it is (see the documentation's guide *Copy or link online data*).

## GSAS data files {#gsas}

A GSAS data file has a title line and a `BANK` record before the points of each detector bank. EasyDiffraction recognises it by that record, whatever the file's extension (`.gss`, `.gsa`, `.gda`, `.gsas`, `.fxye`, `.raw` and `.xra` are common).

| Steps in the `BANK` record | Records read | Experiment |
| --- | --- | --- |
| `CONST` or `CONS` | `STD` (or none named), `ESD`, `ALT`, `FXY`, `FXYE` | Constant wavelength or time of flight |
| `RALF`, `SLOG` | `ALT`, `FXY`, `FXYE` | Time of flight |

- Choose the experiment's beam mode before you load the file. At constant wavelength, `x` becomes 2θ in degrees. For time of flight it becomes the centre of each bin in microseconds, and the intensity and its uncertainty are per microsecond.
- Time-of-flight intensities in a GSAS file are the counts of each bin, so they are always divided by the bin width. Their uncertainties are divided too. The app tells you so after each load, and Python gives a warning. This is wrong for a file that already holds intensities per microsecond, and for counts that were multiplied by the bin width once more. The file does not show either case, and GSAS and GSAS-II read it wrongly too. In Mantid, save counts with `MultiplyByBinWidth=False` and data already divided by the bin width with `MultiplyByBinWidth=True`, then load the new file.
- A file of several banks gives one dataset per bank. Bank 0, the incident beam monitor, is left out.
- Points with an intensity of zero or below, or without an uncertainty, are left out.
- The detector angle and DIFC are taken from the file when it gives them. They never replace a calibration you already have: a bank keeps the calibration and the peak profile of the bank with the same number, and any other bank takes the file's values and starts with the settings of a new experiment. At constant wavelength it keeps your wavelength and polarisation.
- If the file gives no DIFC for a bank, the app asks for it, with one field per bank. When you load several files at once, each field also names its file. If it gives no detector angle, the angle starts at 90° and a message tells you.
- If your experiment is calibrated but has no bank numbers, its calibration goes to the one bank whose DIFC is within 5 % of it. If several banks are that near, or the file gives no DIFC, the data are not replaced: create a new experiment and load the file there. If no bank is that near, each bank takes the file's values, and a message tells you.
- The data are always copied into the project, never linked. Files loaded as a scan are stored as text files of `x`, intensity and standard uncertainty. They keep the source's comments and add the lines `TEMP` (in kelvin) and `# detector_twotheta=` where the file gives those values. A new extraction rule of the scan reads the temperature as it is.
- The load dialogs tick **Copy data into the project** for GSAS files, also when you choose many files at once.
- A scan, and a series of joint fits, takes one pattern from each file. A GSAS file with several banks is refused there: load such files as separate experiments.
- A point whose uncertainty is zero, or practically zero beside those of the other points, was not measured. It is kept and left out of the fit, also in a scan or series.
- A folder loaded as a scan must hold its patterns in one file type. One with the same patterns as `.dat` and `.gss` files is refused, and the message names a file. A `.raw` file counts only if it is a GSAS file. In a folder at a web address, `.raw` files are downloaded only when the folder has no other data. If there is only one and it is a GSAS file, it is loaded as one experiment.

Any other layout is refused, and so is a truncated bank or a file that does not show how wide its bins are. The message names the file and the reason. Export each bank of such a file to a text file instead, with the intensity per microsecond for time of flight.

## NeXus pattern files {#nexus}

A NeXus file gives the pattern of its entry's default `NXdata` group: the signal, the x axis its `axes` attribute names, and the errors when there are any. The axis may be 2θ in degrees, time of flight in µs, or Q in Å⁻¹, which becomes 2θ through the wavelength the file gives. The file's wavelength, and for time-of-flight data each bank's d-to-TOF calibration and 2θ, preset the experiment's values, which stay editable. MAX IV DanMAX azimuthal integration files are read too.

- A time-of-flight file of several banks loads as one experiment per bank in the app, or with `ExperimentFactory.banks_from_data_path` in Python, named after `bank<k>` or the NXdata group.
- A signal with two dimensions is a series, one pattern per row. When you choose such a file with **From files on this computer…**, the app asks whether to load all its patterns for a sequential fit, which needs a project with one experiment and turns it into a scan, or the first pattern only. Choose the file on its own; together with other files it is refused. Several files of one pattern each load as separate experiments, not as a scan. After loading all patterns, choose Sequential fitting to fit every row. Python's `ExperimentFactory.from_data_path` gives the first pattern only. A project whose scan already declares the file reads only the rows it shows or fits, and `Project.load` followed by `project.analysis.fit()` fits it from Python when its fitting mode is sequential or independent. A first load from a web address reads the whole file; a project that already links it can read a larger file in checked blocks where the host allows it.
- The app opens NeXus files from your computer with **From files on this computer…**. The web app reads a chosen file whole, up to 50 MB; load a larger one there from the collection or a web address, or open a project that holds it.
- `python -m edi` and the standalone `edi fit` fit a project prepared this way.

The documentation's guide *A project from scratch in the app* gives the full reading rules.

!!! note "Check the imported pattern"

    Inspect the units, range, retained observations and any import messages. A readable file is not evidence that its columns or units describe the measurement you intended.

## Observations and calculation ranges

A fit-ready experiment declares its observations and uncertainties; a simulation experiment declares a calculation range instead. A project may contain both kinds: calculation covers all of its experiments, while fitting uses those with observations.

## Saving a pattern or a structure {#pattern-csv}

The buttons in the bottom-left corner of the main view save what is shown: the image, and beside it the pattern's numbers as CSV, or the structure as CIF. For a scan, the CSV button saves the shown dataset or all of them, calculated with the parameters stored for each dataset. The web app downloads the files, several as one `.zip`.

A pattern's CSV has one header row and one row per measured point:

```text
two_theta,intensity_meas,intensity_meas_su,intensity_calc,intensity_bkg,intensity_calc_nuclear[cosio],intensity_calc_magnetic[cosio]
18.4,530,23,512.3,40.1,405.8,66.4
```

| Column | Meaning |
| --- | --- |
| `two_theta` or `time_of_flight` | The point's position, in degrees or µs |
| `intensity_meas`, `intensity_meas_su` | The measured intensity and its standard uncertainty |
| `intensity_calc` | The calculated intensity, the background included |
| `intensity_bkg` | The background |
| `intensity_calc_nuclear[…]`, `intensity_calc_magnetic[…]` | Each structure's nuclear and magnetic part, without the background |

For a scan, `analysis/results.csv` keeps each parameter rounded to its uncertainty, so a pattern calculated later from those values differs a little from the one **Save patterns** writes during the fit, most at sharp peaks.

An excluded point has empty calculated cells. A pattern without measured data has no measured columns, and a structure without magnetic scattering has no magnetic column. For a single crystal the file lists the reflections.

## Saving and sharing a project

Hand on the complete project folder or archive to keep its saved model, embedded observations and analysis choices, and keep any external scan inputs as well. A report is a separate output, and saving a project does not create one automatically.

The exact file dialogs, import messages and write-back behaviour are interface-specific:

- [Application: measured-data import](../application/experiment/experiments.md) and [saving projects](../application/project/index.md).
- [Python: experiment input](../python/experiments.md) and [project loading and saving](../python/projects.md).
- [Command line: accepted project inputs and output destinations](../cli/files.md).

See the shared [:ed-report: Report](analysis-workflow/report.md) stage for document formats and provenance.
