# 0138. Bruker measured data files

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** ✅ `core/src/bruker_data.cpp`, read by `read_data_file`; the shared file-type list, the folder rule
  and the scan copy in `core/src/adapter.cpp`, used by the app, the web app and Python
- **Priority:** High
- **Forward constraint (binding on new features):** a reader of `.raw` files goes by the magic bytes, never by the name.
  A Bruker file whose x, intensity or counting cannot be decided is refused.

## Context

Bruker diffractometers write binary `.raw` files (four versions) and zipped XML `.brml` files. Bruker publishes no
specification. The sources for the rules below are the open readers, read as documentation and checked against real files:

- xylib's `xylib/bruker_raw.cpp` (LGPL-2.1), versions 1 to 4; its version 3 follows Bruker's DIFFRAC^plus XCH 5.0 manual;
- GSAS-II's `G2pwd_BrukerRAW.py` and `G2pwd_BrukerBRML.py`;
- geddes's `src/bruker.rs` (MIT) and openreadout's `crates/openreadout-xrd/src/raw.rs` (Apache-2.0), for the version 3 and 4
  record sizes and the BRML data views.

## Decision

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

## Consequences

- A Bruker file loads with edi's x and counts from the app, the web app and Python. The command lines load no measured
  data, as for GSAS data.
- The same counts and angles as xylib and geddes on the real files checked (the task's comparison summary).
- Processed exports are refused; the user loads the raw measurement or a column export.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Recognise `.raw` by its name, as GSAS-II offers it | Rejected: STOE and GSAS write files of that name |
| Take `max(1, y)` as the variance of any value, as GSAS-II does | Rejected: it gives processed data uncertainties it does not have |
| Ignore BRML's absorber factor, as GSAS-II does | Rejected: the stored values are the counts times it, so the uncertainty would be too small by √f |
| Read version 4 records of 8 bytes by their first `float32`, as openreadout does | Rejected: the second value is undocumented, and the one sample is a processed export |
| A hand-written XML reader | Rejected: more code to own than a small, widely used parser |
| Expat, which the desktop app links through Qt | Rejected: the core, the Python package, the command line and the web app would have to link or compile it too, and its callbacks need more code than pugixml's tree |
