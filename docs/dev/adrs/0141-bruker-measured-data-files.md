# 0141. Measured data files of diffractometers

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** ✅ `core/src/instrument_data.cpp` (which maker, by content) with one reader per maker:
  `bruker_data.cpp`, `panalytical_data.cpp`, `rigaku_data.cpp`, `stoe_data.cpp`, `cif_data.cpp` and `fullprof_data.cpp` (ILL, shared
  with the FullProf importer). Read by `read_data_file`; the shared file-type list, the folder rule and the scan copy in
  `core/src/adapter.cpp`, used by the app, the web app and Python
- **Priority:** High
- **Forward constraint (binding on new features):** a reader of `.raw` and `.dat` files goes by what the file holds, never
  by the name. A file whose x, intensity or counting cannot be decided is refused, naming its maker and format. A new
  maker's reader joins `instrument_data_maker` and this ADR.

## Context

Bruker diffractometers write binary `.raw` files (four versions) and zipped XML `.brml` files. Bruker publishes no
specification. The sources for the rules below are the open readers, read as documentation and checked against real files:

- xylib's `xylib/bruker_raw.cpp` (LGPL-2.1), versions 1 to 4; its version 3 follows Bruker's DIFFRAC^plus XCH 5.0 manual;
- GSAS-II's `G2pwd_BrukerRAW.py` and `G2pwd_BrukerBRML.py`;
- geddes's `src/bruker.rs` (MIT) and openreadout's `crates/openreadout-xrd/src/raw.rs` (Apache-2.0), for the version 3 and 4
  record sizes and the BRML data views.

Laboratory diffractometers of other makers, and the ILL's older instruments, write their own files too. The sources are
listed with each maker below.

## Decision

### Bruker

1. **Versions.** The first bytes decide: `RAW ` is version 1, `RAW2` version 2, `RAW1.01` version 3 and `RAW4.00` version 4.
   Each header holds zero bytes, so a text file titled `RAW` is never taken for one. Another version string after `RAW` and
   a digit is refused by name. A `.raw` file with none of these, such as a STOE or GSAS file, is not a Bruker file. BRML is a
   zip archive with `Experiment0/DataContainer.xml`. A `.brml` zip without it is still read as BRML, so it is refused as
   one, naming what is missing.
2. **x.** Degrees of 2θ: a start and a constant step in every RAW version, or, in a version 3 range whose mask sets bit 0,
   the 2θ measured at each point. In BRML each point's `TwoTheta` column. Only scans that move 2θ are read: version 3
   types 0 to 2 and version 4's `Locked Coupled`, `Unlocked Coupled` and `Detector Scan`. Another scan is refused by name.
3. **Intensity and uncertainty.** RAW files hold counts as `float32`, so an intensity must be a whole number, and its
   uncertainty is its square root. A file of other values (processed data, such as a background-subtracted export) is
   refused. A version 4 range is read only with 4-byte records; another record size is refused. In BRML the stored value
   is the counts times the point's absorber factor `f`, so it divides back to whole counts and its uncertainty is
   `f·√(y/f)`. When the counting time differs between the points of a scan, the intensity and its uncertainty are divided
   by it, giving counts per second. Otherwise, or when a BRML scan gives no counting time, they stay counts. A BRML scan
   recording more than one channel per point is a detector frame and is refused. Every refusal names the file and its
   format, such as `Bruker RAW version 3` or `Bruker BRML`.
4. **Wavelengths.** Kα1, Kα2 and their ratio, from the file header (versions 2 and 3, version 4's tube record, BRML's tube).
   They preset the experiment's wavelength fields, which stay editable. A Kα2 or ratio of 0 means one wavelength: an X-ray
   experiment then takes 0 for both. A version 1 file gives Kα1 without a ratio, so only the wavelength is preset.
5. **Ranges.** Each range or scan is a dataset block of one experiment, named `<name>_scan<k>`, by the route several GSAS
   banks take (ADR-0136). A range that ends before its point count, a BRML scan with fewer points than it declares, and an
   archive missing a listed scan are refused.
6. **Not read.** The version 4 and BRML temperatures: GSAS-II reads a version 4 value at a place no other reader names, and
   guesses BRML columns, and no sample gives one.
7. **pugixml and miniz.** BRML's zip archive is opened with miniz, which the core already compiles in for project archives
   (`core/src/project_archive.cpp`). Its XML (and that of the XML formats that follow) is read with pugixml 1.15 (MIT),
   compiled into the core the same way, without XPath. The Expat that `DEPENDENCIES.md` lists is a shared library that Qt
   links into the desktop app only: the core, the Python package, the command line and the web app have no copy of it.
8. **Copied, never linked**, as GSAS data (ADR-0136, point 10). A project cannot link a Bruker file or read it in place,
   and the load dialogs tick and lock **Copy data into the project** for one. A scan's Bruker files are written into the
   project as `.xye` text with the sample's name as their title. A Bruker file of several ranges is refused in a scan.
9. **Files and folders.** `.brml` joins the shared file-type list that the dialogs, the web search and the assistant read.
   `.raw` is listed already. The folder rule (ADR-0068) takes a `.raw` file only when it holds a Bruker magic or a GSAS
   `BANK` record, so an unknown `.raw` file stays out of a folder and is refused when chosen. A folder mixing Bruker files
   with other data is refused as a scan by name, as one mixing GSAS files is.

### Every maker

10. **Which reader.** `instrument_data_maker` names the maker from what the file holds: Bruker's RAW magics or BRML archive,
    STOE's magic, the XRDML namespace, RAS's first line, a RASX archive's `Data<k>/Profile<k>.txt`, or an ILL header (point
    18). A file with an extension only one maker uses (`.brml`, `.xrdml`, `.ras`, `.rasx`) is that maker's even when it is
    damaged, so it is refused as one, naming what is wrong. Every refusal names the file, the maker and the format.
11. **The route.** Every maker's file takes the Bruker route above: the scans become dataset blocks (point 5), the file is
    copied into the project and never linked (point 8), and a folder takes it by content (point 9). `.xrdml`, `.ras` and
    `.rasx` join the shared file-type list as their own types; a STOE `.raw` file and an ILL `.dat` file keep the types of
    their extensions and are told by content. Several makers' files in one folder are refused as a scan, naming the first
    that differs.
12. **Wavelengths.** As point 4. A file whose scans give different wavelengths (the measurements of an XRDML file) presets
    each dataset block with its own. An XRDML file also names an `intended` line, but it is not read: two real files that
    say `K-Alpha 1` (a PW1800 LaB6 pattern and an Empyrean scan) show every high-angle peak with a Kα2 line at half its
    height, so the file's own ratio is kept.

### PANalytical XRDML

Sources: Malvern Panalytical's published XRDMeasurement schemas 1.0 to 1.7 and 2.0 to 2.3, with GSAS-II's
`G2pwd_Panalytical.py`, xylib's `xrdml.cpp`, Profex and openreadout as readers.

13. **Versions.** The version is the root namespace's, `http://www.xrdml.com/XRDMeasurement/<version>`. 1.0 to 1.7 and 2.0
    to 2.3 are read; another is refused by name. Every `scan` of every `xrdMeasurement` is a dataset block. A measurement
    other than `Scan` or `Repeated scan`, such as an `Area measurement`, is refused, and so is a scan whose `scanAxis` is
    not `2Theta`, `Gonio`, `2Theta-Omega` or `Omega-2Theta`.
14. **Points.** x is the `2Theta` positions: `listPositions`, or start and end with an even step. 1.x files hold
    `intensities`, the counts times the beam attenuation factor `a`, so `σ = √(y·a)`. 2.x files hold the counts `c` as the
    detector gave them, so `y = c·a` and `σ = a·√c`. A 2.x divergence correction is refused, as the schema does not say how
    it combines with the counts. Per-point counting times that differ divide as in point 3. A list whose length differs
    from the intensities is refused.

### Rigaku RAS and RASX

Sources: GSAS-II's `G2pwd_rigaku.py`, Profex and openreadout, checked against real files; Rigaku publishes no
specification.

15. **Layouts.** A RAS file is Latin-1 text beginning `*RAS_DATA_START`, each `*RAS_HEADER_START` block a dataset block.
    A RASX file is a zip archive whose `Data<k>/Profile<k>.txt` and `Data<k>/MesurementConditions<k>.xml` (Rigaku's
    spelling) are a dataset block each, in the numeric order of `k`. Only `TwoTheta`, `TwoThetaTheta` and `TwoThetaOmega`
    scans in degrees are read. Scans of one 2θ range at different ω, χ or φ are a reciprocal-space map and are refused.
16. **Counts.** `counts` are taken as they are with `σ = √y`, whole or not. Files from a HyPix detector hold counts that
    are not whole, and no reader or note says how they relate to the counts measured, so √y is the usual estimate there
    (GSAS-II takes the same), not a counting statistic. `cps` take the time per point from the step and a speed in degrees per minute (also when a continuous scan gives
    no speed unit), or the seconds per step, and `σ = √(y/t)`. A third column (an attenuator factor) other than 1 is
    refused, as no file shows what it means. A RAS block with fewer points than `MEAS_DATA_COUNT` is truncated and refused.
    The wave type (RAS `MEAS_COND_XG_WAVE_TYPE`, RASX `WaveType`) says which lines the beam holds: `Ka` presets Kα1 and
    Kα2 with the usual ratio of 0.5 (GSAS-II's default), as the files give no ratio; `Ka1` presets Kα1 alone and `Kb` Kβ
    alone. A file that does not say is taken as `Ka`, the tube's beam without a monochromator. The real files agree with
    what they state: those saying `Ka` show a Kα2 line at half height, and a `Ka1` scan shows none.

### STOE RAW

Sources: Profex and xrdpattern, checked against one real file.

17. **Version 1.06, one range.** A STOE file begins `RAW_1.06Powdat`; its `_` tells it from Bruker's magics. Another
    `RAW_` version is refused by name when loaded and left out of a folder. The range header at byte 2048 gives the point
    count, start, end and step; an end that the others do not give, a range too small for its points, or a second range
    is refused. The counts are 4-byte or 2-byte integers, by the range's size, with `σ = √y`. No wavelength is read: the
    place the readers use gives no anode's lines in the real file.

### ILL

Sources: WinPLOTR's user guide ("The data files format"), checked against FullProf's examples; edi's FullProf importer
already read these layouts and now shares its reader (`core/src/fullprof_data.cpp`).

18. **Layouts.** FullProf's `Ins=3` (D1B, D20), `Ins=6` (D1A, D2B) and `Ins=5` (two-axis with monitors). A `.dat` file is
    read as one only when every header line matches its layout; otherwise it stays a column file. A file whose points end
    before its header's count is refused. The files give no wavelength, which the user enters.
19. **Uncertainties.** `Ins=3`: `σ = √(y/w)`, with `w` the detectors summed at the point. `Ins=6`: `σ = √(y·c/w)` and
    `Ins=5`: `σ = √(y·c)` or the listed values, with `c = Monitor1/Monitor2`. An intensity at or below zero
    listed with its own σ is kept as it is; the import of a FullProf project makes it 0.0001, as FullProf does.
    WinPLOTR's guide writes `c` squared, but
    FullProf's own fit of its `maghem.dat` example (monitors 12000 and 3000) gives an expected R of 5.84, which the linear
    ratio reproduces (5.82) and the square does not (11.6). An `Ins=6` file's sample temperature is read when above 0.

### CIF lists with weights

Source: the powder dictionary (`cif_pow.dic`), `_pd_proc.ls_weight`: "Weight applied to each profile point", which is 1/u² for
a standard uncertainty u, and "A weight value of zero is used to indicate a data point not used for refinement".

20. **Layout.** A file that starts with a data block and names powder items (`_pd_`), in either spelling (`_pd_proc.ls_weight`,
    `_pd_proc_ls_weight`), read by edi's CIF lexer. A list is a measured pattern when it names a position (2θ or time of
    flight) and a measured or processed intensity, `_pd_meas_*` or `_pd_proc_*`; a calculated intensity or a background never
    is one. A file without such a list is refused. The lexer reads every such file on a load. A project can still link one,
    and a scan copies it as it is, when each of its lines of two or three numbers is one row of that list, x, intensity and
    s.u., so the reader of plain columns finds the same. A list whose rows go over several lines is written as columns for a scan. The name of the position says 2θ or time of flight; an experiment
    of the other one refuses the file, and a saved project that links such a file opens without its data and says why. A
    reflection load does not ask for this layout.
21. **Uncertainties.** For each point the first that is given: the `_su`, `_esd` or `_sigma` column, the brackets of
    `19.00(31)`, a weight, `σ = 1/√w`. A column of `?` in every row counts as absent. A point with none of them, where others have one, is skipped. A weight of 0 leaves its
    point out in every case, whatever becomes of the other uncertainties, and the load gives the number of such points. A
    CIF imported as an experiment takes the same points with the same uncertainties (`crysta::stated_uncertainty` and
    `crysta::judge_points`, crysta ADR-0106). Both refuse a bracket that contradicts the column, naming the row. A list of position, intensity and other
    columns only is refused by their names, and so are two columns of one item, such as both spellings of the weight.
    `σ` from a weight is exact, also beside points that take theirs from the column: equal values are kept, where a supplied column of them counts as missing (crysta
    ADR-0081). A `σ` so small that a reopened project would take it for not measured is so already at the load, which
    says it. The copy of a scan's file says in a line that its values are exact; older versions do not know that line.
    A file with no other weight than 0 is refused. A weight that is negative or no number is refused,
    naming its line and column. A row with an unknown value (`?`, `.`) is skipped, and the load says how many.
22. **Several lists.** The first measured pattern is read, and the load says so: NIST's files hold the measured pattern first
    and the calculated one after it.

### FullProf start, step and end

Source: FullProf's manual, `Ins=0`.

23. **Tried last.** Such a file is no diffractometer's layout here: crysta's reader of plain columns takes it, and only
    where twenty lines or more give one or two points (crysta ADR-0081). It is read so when at least as many
    intensities follow as the start, step and end give points; the load says how many values after them were not read.
    Otherwise the points found stay, and the load gives both numbers. A scan refuses such a file, naming the line.
    A file whose intensities stand two or three to a line reads as columns, as it always did: its `.pcr` project imports it.

## Consequences

- A Bruker, PANalytical, Rigaku, STOE or ILL file loads with edi's x and counts from the app, the web app and Python. The command lines load no measured
  data, as for GSAS data.
- The same counts and angles as xylib and geddes on the real files checked (the task's comparison summary).
- Processed exports are refused; the user loads the raw measurement or a column export.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Recognise `.raw` by its name, as GSAS-II offers it | Rejected: STOE and GSAS write files of that name |
| Read every `.dat` file that FullProf could read as ILL | Rejected: column files share the extension, so only a whole matching header decides |
| Apply XRDML 2.x divergence corrections by multiplying, as Profex does | Rejected: the schema does not define it, and openreadout refuses them too |
| Read STOE files of several ranges and the wavelength at bytes 322 and 326 | Rejected until more files confirm the layout: the one real file has one range and no anode's lines there |
| Take `max(1, y)` as the variance of any value, as GSAS-II does | Rejected: it gives processed data uncertainties it does not have |
| Ignore BRML's absorber factor, as GSAS-II does | Rejected: the stored values are the counts times it, so the uncertainty would be too small by √f |
| Read version 4 records of 8 bytes by their first `float32`, as openreadout does | Rejected: the second value is undocumented, and the one sample is a processed export |
| A hand-written XML reader | Rejected: more code to own than a small, widely used parser |
| Expat, which the desktop app links through Qt | Rejected: the core, the Python package, the command line and the web app would have to link or compile it too, and its callbacks need more code than pugixml's tree |
