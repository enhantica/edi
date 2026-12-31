# 0136. GSAS measured data files

- **Status:** Accepted
- **Date:** 2026-12-10
- **Implementation:** ✅ `core/src/gsas_data.cpp`, used by every way measured data is loaded and by the FullProf import
- **Priority:** High
- **Forward constraint (binding on new features):** a reader of patterns asks `is_gsas_data_file` before it reads plain
  columns. A layout whose x or normalisation the file does not decide is refused.

## Context

Time-of-flight instruments commonly export GSAS data files. Read as plain columns, such a file keeps its intensities
multiplied by the bin width and mixes its banks into one pattern. The sources for the rules below are:

- the GSAS Technical Manual (LAUR 86-748, 2004), pages 216-219 for the records, 127 for the intensity, 214 for the
  channel position;
- GSAS-II's reader, `GSASII/imports/G2pwd_fxye.py`, and its time-of-flight step in `GSASIIscriptable.py`;
- Mantid's writer, `Framework/DataHandling/src/SaveGSS.cpp`.

## Decision

1. **Layouts.** The last word of the `BANK` record is the record type, `STD` when left out. The title line may hold any
   byte, as some programs fill it up; an ASCII control character is read as a blank.

   | Steps | STD, ESD | ALT, FXY, FXYE | Beam mode |
   |---|---|---|---|
   | `CONS`, `CONST` | read | read; for time of flight only with constant steps | the experiment's |
   | `RALF`, `SLOG` | refused | read | time of flight |
   | any other (`LOG6`, `TIME_MAP`, `LPSD`, `COND`, `CONQ`, `EDS`) | refused | refused | |

   The refused ones have no formula in the manual, or the manual and GSAS-II read them differently.
2. **Units.** At constant wavelength x is in 0.01°, in `ALT` records in 1/32 of that. For time of flight it is in µs, in `ALT`
   records in 1/32 µs. `ALT` intensities without a decimal point are in thousandths in a file marked as Mantid's, and in
   ten-thousandths in any other, the manual's `F7.4`. With a decimal point they are as written. A bank mixing both is
   refused.
3. **Uncertainty.** `STD` holds the mean of `n` counters, so its uncertainty is √(y/n); `FXY` takes √y; the others give it.
4. **Bin centres.** edi's time of flight is the centre of the bin. `CONS` positions are starts. In `RALF` and `SLOG` the first x
   is compared with the start and first width in the `BANK` record, within their rounding. Mantid writes centres. A file
   that fits neither reading, or both without Mantid's mark, is refused. Centres in `FXY` and `FXYE` records are the
   positions edi keeps, so they stay spelled as the file has them (ADR-0017), in a scan's copy too.
5. **Bin widths.** The step for `CONS`. Starts are taken as written: a width is the distance to the next start, and the last
   record only closes the bin before it. The `BANK` record's first width is a summary of the data, and the x are the data
   (GSAS-II reads the x alone): a first width that contradicts the record by more than their rounding and 5 % of the
   width is refused, because such a record describes other bins than the file holds. From centres the bins must touch, and the first edge and width come from the `BANK` record. A section of
   three or more bins with a constant step or ratio `r` takes the step, or `2x(r-1)/(r+1)`, when its first width agrees
   with the edge before it. Any other bin ends as far after its centre as it starts before it. Rounding adds up from one
   such bin to the next, so the file is refused once it could change a width by more than 5 %.
6. **Normalisation.** Time-of-flight intensities are per µs, and every file is divided by its bin widths. The format holds the
   counts of each bin (manual, page 127), and GSAS-II divides every file too. Mantid's comment about multiplying changes
   nothing: the option brings a distribution to that form, and counts are saved without it. Mantid writes the same header for
   data in other units, so no reader can tell when this is wrong. The app therefore says after each load that
   converted a file, once for all its files, that it divided the intensities and their uncertainties, and Python warns
   once per call. Mantid does not multiply `ALT` records, so `ALT` with that comment is refused.
   Constant-wavelength intensities stay as written.
7. **Points.** Fewer points than the `BANK` record says is a truncated bank and is refused. Further `FXY` and `FXYE` rows are
   kept. An intensity of zero or below is left out, as from every data file, when it has no uncertainty of its own (`STD` and
   `FXY` give none), and so is a positive one without an uncertainty.
   A zero uncertainty given beside positive ones (`ESD`, `ALT`, `FXYE`) marks a point that was not measured: it is kept and
   left out of the fit (ADR-0126). A practically zero uncertainty (ADR-0126) is read as a zero one; a larger one
   stays as it is, however small. A column with one value for every row, or without a usable one, counts as missing, and the
   square roots of the counts take its place (ADR-0126). This is judged on the numbers of the file, before the division by
   the bin width: afterwards one value for every row would no longer be one, and the square root would not be that of the
   counts. A bin that this leaves out stays out, also where counts replace the uncertainties of the others.
8. **Banks.** Each bank is a dataset block of one experiment (ADR-0134), named `<name>_bank<n>`. Bank 0, the incident beam
   monitor, is left out. Two banks of one number are refused.
9. **Header values.** The angle and DIFC from Mantid's comment fill the instrument of an experiment without a calibration. They
   can be the plain geometry, so they never replace a calibration. Loaded into a dataset of several banks, a bank with
   the number of an existing one keeps that bank's calibration and profile. Every other bank starts as a new experiment does, without
   the calibration, instrument file, corrections, profile or special reflections of another detector, and takes the file's
   values. At constant wavelength it keeps the beam: the wavelength, its second line and the polarisation. A message says
   when settings were left out this way. The load asks for each DIFC the file does not give, one field per file and bank, and says
   when an angle is missing and starts at 90°. A file of one bank is loaded into the experiment the user chose, whatever
   its number, and keeps that setup. An experiment with a calibration but no bank numbers gives it
   to the one bank with a DIFC within 5 %. If several are that near, as on the two sides of an instrument, or the file
   gives no DIFC, replacing the data is refused; as a new experiment every bank takes the file's values. If none is
   that near, every bank takes the file's values too. A message says when the calibration was not used.
   `read_gsas_header` gives these values, the flight paths and each bank's temperature without reading the points. The
   comments of bank 0 give no temperature.
10. **Copied, never linked.** The points are converted once and kept in the project. A scan's GSAS files are written into the
    project as `.xye` text with their comments, the angle, and the temperature as `TEMP <K>`, the form a new extraction rule
    looks for. The scan's reader judges the uncertainties of the copy by the same rule, so a scan reads a file as a load of
    its own does. The load dialogs tick and lock **Copy data into the project** when a chosen file is a GSAS file, whatever
    the number of files. A worker reads the files for this before the dialog opens. A folder of GSAS files is copied too, and
    a web address to a single one asks again with the box ticked.
11. **Folders.** The one folder rule (ADR-0068) takes GSAS files too: a folder of one GSAS type is a scan, and one that
    also holds the patterns in another type is refused as a scan by name. What a file holds counts: a GSAS `.txt` beside
    plain `.txt` files is refused too. A `.raw` file counts when it has a `BANK` record, because diffractometers write
    binary files of that name. A web folder's `.raw` files can be read only after their download, so they are fetched
    when the folder has no other data, and then chosen by the same rule. A folder with one file edi can read, on this
    computer or the web, is loaded as one experiment without the datasets dialog; the `.raw` files left out are named in
    Messages, and a folder with none is refused, its details naming them. A folder with an edi index keeps all the files of its entry. In a series of joint fits the groups stay as
    the dialog showed them: files of several extensions are stored as `<name>.xye` with their extension kept in the
    name.
12. **FullProf import.** It takes the records from the same reader and keeps FullProf's own units and normalisation (ADR-0096).

## Consequences

- A GSAS file loads with the x and intensity edi's profile functions expect, from the app, Python and the web.
- A file edi cannot decide is refused with its reason, and the user exports it as plain columns.
- GSAS's own `TIME_MAP` files are not read.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Divide by the distance to the next x, or half the distance between the neighbours | Rejected: for logarithmic bins both differ from the true width by more than the files' rounding |
| Shift every x by half a bin, as GSAS-II does | Rejected: Mantid's files already hold centres |
| Read `LPSD` and `LOG6` as constant steps, as GSAS-II does | Rejected: the manual says the steps are not constant |
| Divide a Mantid file only when it says that it multiplied | Rejected: the comment does not say whether the data were counts or a distribution, and counts are saved without it |
| Refuse files that could be in other units | Rejected: that is every file Mantid writes |
| Give the calibration to the nearest bank, or to the first | Rejected: two detectors can have almost the same DIFC, and banks can be in any order |
| Link GSAS files | Rejected: a scan and a linked file are read as plain columns by the engine |
