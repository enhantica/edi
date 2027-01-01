# A project from scratch in the app

You can build a project in the app without preparing any file first: create a structure, create an
experiment, load its measured pattern from a plain text file, and fit.

## A structure

On the Structure page, **Create structure** opens a small window with the **Structure** and **Calculation**
choices; **Create** adds a structure named `structure1` (then `structure2`,
and so on) with one oxygen atom at the origin in space group P b n m, a = 10, b = 6 and c = 5 Å. Edit
its space group, cell and atom sites into the structure you need. The type of an atom is picked in a
periodic table, which lists the isotopes with their abundances, scattering lengths and cross sections.
Coordinates entered rounded, such as 0.33 0.67 for ⅓ ⅔, can be moved onto the special position they stand for, with a
message; to keep the atom elsewhere, name that Wyckoff letter. A plain `Eu` with a magnetic moment is
taken as Eu²⁺ when neither an ion nor a form factor is given: for Eu³⁺, choose that ion in the **Magnetic moments** table.
The structure is linked to no experiment yet.

The toolbar of the structure view shows and hides parts of the picture with one button each: **Labels**,
**Bonds**, **Polyhedra**, **Cell** (the outline of the unit cell), the magnetic moments and **Axes**. The unit
cell was a tick box in the sidebar before version 26.21.

Removing a structure also removes every experiment's link to it, in one step that **Undo** puts back,
and the status bar's Messages names the experiments that lost the link.

## An experiment

On the Experiment page, **Create experiment** adds an experiment named `experiment1` (then
`experiment2`, and so on), linked to every structure of the project. Until it has data it is a
simulation: choose its type, and the start, end and step of the range its pattern is calculated over.

The dialog also asks for the wavelength, or for the d-to-TOF conversion of a time-of-flight experiment.
An instrument file fills these values, and you can change them. A value that cannot be used is explained under
the fields, and **Create** waits until it is corrected.

The dialog can also load an instrument file and measured data. It stays open while they load and shows each
file's path. **Create** adds the experiment with its files, and one **Undo** takes them back together. **Cancel**
leaves the project as it was.

## Its data

**Load ▾** in the experiment's Datasets cell reads a plain text file with two or three columns,
`x y` or `x y σ`, separated by spaces, tabs or commas. Numbers with a decimal comma (`10,02`) are
read too, with spaces, tabs or semicolons between the columns; a file whose commas could mean either
is refused. x is 2θ in degrees for a constant-wavelength
experiment and time of flight in µs for a time-of-flight one. The menu has a line for
each place the data can be: **From files on this computer…**, **From a folder on this computer…**,
**From EasyDiffraction database…** and **From web address…**. Files of a folder that edi cannot read are left out:
**Load N datasets as** says how many, and **Messages** names them. The file dialog's list of types names the kinds of file
edi reads: text columns, GSAS / GSAS-II, instrument raw, Bruker, PANalytical, Rigaku and NeXus / HDF5. GSAS data
files are always copied into the project, and one of several detector banks gives one dataset per bank.
Bruker data files (`.raw` versions 1 to 4, and `.brml`) are always copied too. A file of several ranges gives one dataset
per range, and the tube's Kα1 and Kα2 fill the experiment's wavelengths. A `.raw` file is read by what it holds, so one
written by another program is refused, and a file of processed values, which are not counts, is refused too.
edi also reads, and copies in the same way, the files of other diffractometers: PANalytical `.xrdml`, Rigaku `.ras`
and `.rasx`, STOE `.raw` (version 1.06, one range) and ILL `.dat` files in FullProf's D1B/D20, D1A/D2B and two-axis
layouts. Each scan gives one dataset. STOE and ILL files give no wavelength, so enter it in the experiment. A Rigaku
file gives the lines its wave type names, Kα1 and Kα2 or Kα1 alone. Counts that are not whole numbers, as some Rigaku
detectors write, get √y as their uncertainty. A Rigaku map of many scans at different ω is refused, as it is not a
powder pattern.
A powder CIF is read by the names of its columns:
a position with a measured or processed intensity, and its uncertainty. Where the file gives weights instead
(`_pd_proc_ls_weight`), the uncertainties are 1/√weight. A weight of 0 leaves its point out of the fit, also beside an
uncertainty. **Import CIF** takes the same points with the same uncertainties. The copy
of a scan's file marks such uncertainties as exact; older versions ignore that mark and may judge them anew.
A FullProf file of a start, a step and an end followed by the intensities is read too, with √y as the uncertainty. Where its
intensities stand two or three to a line it looks like columns: import its `.pcr` project instead. When a long file gives
only one or two points, the load says so: check that it holds rows of x, y and s.u.
Values after the last point are not read, and the load gives their number. A scan refuses a file of this form.
In the web app the browser's file chooser opens and reads a chosen file whole, up to 50 MB. Load a larger NeXus
file there from the data collection (**From EasyDiffraction database…**) or a web address (**From web address…**), or open a
project that already holds it.

From a NeXus file edi reads the pattern its `NXentry` names: the entry's default `NXdata` (or its
only one), that group's `signal` dataset, the x axis its `axes` attribute names, and the errors in
`errors` or `<signal>_errors` when there are any. The axis must say its unit: `deg` for 2θ at
constant wavelength, `us` for time of flight. A Q axis (`1/Angstrom`) becomes 2θ through the file's
wavelength, `instrument/monochromator/wavelength` with its unit (`Angstrom` or `nm`); a Q no neutron of
that wavelength reaches is refused by its value. A file in Q or d without its own wavelength or d-to-TOF
calibration uses the experiment's, once: load one pattern with **Copy data into the project** ticked. It cannot
be linked, and a series of such patterns cannot be loaded, because a later fit of the wavelength or calibration
would move the data when the project is opened again. Bin edges are read as their midpoints. The file's
wavelength presets the experiment's, and for a time-of-flight pattern in `data_bank<k>` the bank
`instrument/bank<k>` presets the d-to-TOF calibration (`difc`, `difa`, `tzero`) and the bank's 2θ
(`polar_angle`); each value must carry its unit, and every preset value stays editable. The app
reads NeXus files from your computer, the collection or a web address; Python
reads them too, and both command lines fit projects that use them. The example
[La₀.₅Ba₀.₅CoO₃ on HRPT, pattern read from a NeXus file](../cli/pd-neut-cwl_lbco-hrpt_nexus/README.md) links such a file
and fits it as the pattern held in the project.

A NeXus file whose signal has two dimensions holds a series, one pattern per row. When you choose one
with **Load ▾ → From files on this computer…**, edi asks whether to load all its patterns for a sequential fit or the
first pattern only. All patterns turn the experiment into a scan with one point per row. This needs a
project holding only that experiment; with several experiments only the first pattern can be loaded.
**Copy data into the project** copies the file, under `scans/<name>/` once the project is saved;
unticked, the scan reads the file where it is. The box starts ticked for a file of up to 50 MB. Choose
**Sequential** on the Analysis page to fit the points. The first pattern only replaces the experiment's
data, and Messages says how many patterns the file holds. Choose such a file on its own: together with
other files it is refused. In a scan made from such a file the experiment refers to the file and the
signal dataset (`_data_source.path` and `_data_source.member`), its points are the rows, keyed `0`,
`1`, … (zero-padded to the same width, `00000` to `43801` for 43 802 rows), and the first point is the
template. A MAX IV DanMAX file (an `NXazint1d` entry, or the older `data1d` and `dataxrd1d` groups)
names its points as plaid-xrd exports them, `<file name>_0`, `<file name>_1`, … in the order of the
rows. Without stored errors, its uncertainties are √(I / norm), from the `norm` dataset beside the
intensities, and the bins no detector pixel reached are left out. The scan reads only the rows it shows
or fits, a whole chunk of the file at a time. A load from the collection or a web address into a scan reads the whole
file first, which the web app allows up to 50 MB, and copies it the same way. A saved project can also
link a series from the data collection or a web address, by its entry or address and the file's
checksum instead of a path. Where the host answers range requests and the file has a checked block
table (saved with the project, or `<address>.blocks` beside the file), the series is read in 4 MiB
blocks, each checked against the table, and only the blocks of the rows a fit reads are downloaded.
Otherwise the desktop app, Python and both command lines download the whole file once into the data
cache, check it, and read the points from there; the web app refuses such a file over 50 MB. **Save
project as…** with **Copy into the project** writes the series file into the project's `scans/<name>/`
folder and links that copy, so the project opens without the original file or the cache; the copy is
checked against the saved checksum, or against the original file, before the link goes. The scan has no
extract rules: there are no data files for them to read.

A time-of-flight NeXus file of several banks (one `NXdata` group per bank, its calibration under
`instrument/<group>`, or `instrument/bank<k>` for a group named `data_bank<k>`) loads as one
experiment per bank, named `<name>_bank<k>` or `<name>_<group>`, each with its own pattern and d-to-TOF
calibration. In Python,
`ExperimentFactory.banks_from_data_path` returns those experiments.

Loaded again over measured data, such a file brings new points, and its TOF offset, TOF linear (DIFC), TOF quadratic
(DIFA) and TOF reciprocal (DIFB) replace those of the experiment or bank. A value that came from a fit stays. Messages
says which values were kept and gives the old number of each one replaced. If you fixed a fitted value, loaded other data
and saved the project, a later load takes the file's value: nothing in the saved project shows any more that it was
fitted.

Banks loaded together, from one file or from several, are put in order once: the highest detector angle first. The angle
comes from the file, also from a heading such as `tth 152.911deg, DIFC 20752.1` in an `.xye` file, which
serves the order only. If a bank has no angle, the larger DIFC goes first; if one has neither, the names decide (`bank2`
before `bank10`). Later changes, saved projects and banks added later do not change the order.

The reader:

- skips every line that is not two or three numbers, such as headers and comments;
- takes σ = √y when the file has no σ column, and for a row whose σ is negative;
- takes σ = √y for the whole column when σ is the same in every row, or zero or practically zero in every row: nobody
  measured it;
- leaves a point out of the fit when its σ is zero, or practically zero beside those of the other points: it was not
  measured. Among bins with few counts, use wider bins instead. Messages says what was done, and *Not measured* beside
  the number of points counts them, with the empty bins (no counts, no σ);
- leaves a point out of the fit when its intensity is exactly 65535 or 4294967295, whatever its σ: detectors write
  these numbers at masked and saturated points. Messages gives their number;
- keeps rows with an intensity of zero or less when the file gives their σ, and skips them when it does not. Messages
  gives the number of those kept;
- sorts the rows by x and keeps the first of two rows with the same x.

A NeXus pattern's rows go through the same rules, and so does every file of a scan. Up to version 26.21 a scan left out
points below zero and kept a count of zero without a σ. Reset a scan begun there before you go on with it, so that all its
files are fitted with the same points.

With few counts per point √y is too small where the counts happen to be low, and the fit comes out too low. Use wider
bins, or a file that gives its σ. A project that holds its data as a copy is judged by these rules again when it is opened.

The reflections of a single crystal keep the uncertainties their file gives. Messages says when these are the same for
every reflection, or practically zero for some or all of them.

One message in the status bar's Messages says how many points were loaded and what was skipped or
changed. The data replaces the simulation's range, whose fields then show the data's start, end
and step, and the experiment's type can no longer change. Its peak profile stays as it was. The
loading popup can change the rest: a value you enter there sets the wavelength or d-to-TOF
conversion, and its checked steps replace the excluded regions with those found in the data (none, if nothing is found), estimate the
background once from the data and bring the scale to the data's level. Uncheck a step to keep
what the experiment had. An experiment still called `experimentN` takes the file's name;
a name you gave it stays.

The Datasets cell then shows the number of datasets (×1); clicking it loads another file in place of the data.
**Undo** takes a first load back, to the simulation. Data that another file replaces cannot be brought
back, so the app asks before it replaces them. With **Copy data into the
project** ticked in the loading popup, saving stores the data in the experiment's `.edi` file, so the
project no longer needs the file you loaded. With it
unticked, the desktop app links the file instead: the project keeps the file's location and reads it
there ([Copy or link online data](copy-or-link-online-data.md#link-a-local-file)).

## Experiments with and without data

A project can hold experiments with data and experiments without. A calculation covers all of them;
a fit uses only the experiments with data.
