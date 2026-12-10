# 0135. GSAS measured data files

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

1. **Layouts.** The last word of the `BANK` record is the record type, `STD` when left out.

   | Steps | STD, ESD | ALT, FXY, FXYE | Beam mode |
   |---|---|---|---|
   | `CONS`, `CONST` | read | read; for time of flight only with constant steps | the experiment's |
   | `RALF`, `SLOG` | refused | read | time of flight |
   | any other (`LOG6`, `TIME_MAP`, `LPSD`, `COND`, `CONQ`, `EDS`) | refused | refused | |

   The refused ones have no formula in the manual, or the manual and GSAS-II read them differently.
2. **Units.** At constant wavelength x is in 0.01°, in `ALT` records in 1/32 of that. For time of flight it is in µs, in `ALT`
   records in 1/32 µs. `ALT` intensities without a decimal point are in thousandths, as GSAS-II reads and Mantid writes
   them, and with one as written. A bank mixing both is refused.
3. **Uncertainty.** `STD` holds the mean of `n` counters, so its uncertainty is √(y/n); `FXY` takes √y; the others give it.
4. **Bin centres.** edi's time of flight is the centre of the bin. `CONS` positions are starts. In `RALF` and `SLOG` the first x
   is compared with the start and first width in the `BANK` record, within their rounding. Mantid writes centres. A file
   that fits neither reading, or both without Mantid's mark, is refused.
5. **Bin widths.** The step for `CONS`. From starts, the distance to the next start, and the last record only closes the bin
   before it. From centres the bins must touch: `2x(r-1)/(r+1)` for a constant ratio `r`, the step for a constant step, and
   the edge shared with the bin before where one changes into the other. `ALT` centres are too coarse for this and are
   refused when a width is needed.
6. **Normalisation.** Time-of-flight intensities are per µs. Mantid's comment says whether it multiplied them by the bin width,
   and they are divided only then. Any other file holds counts per bin, the manual's definition, and is divided.
   Constant-wavelength intensities stay as written.
7. **Points.** Fewer points than the `BANK` record says is a truncated bank and is refused. Further `FXY` and `FXYE` rows are kept.
   An intensity of zero or below is left out, as from every data file, and so is a positive one without an uncertainty.
   Small uncertainties stay as they are.
8. **Banks.** Each bank is a dataset block of one experiment (ADR-0134), named `<name>_bank<n>`. Bank 0, the incident beam
   monitor, is left out. Two banks of one number are refused.
9. **Header values.** The angle and DIFC from Mantid's comment fill the instrument of an experiment without a calibration. They
   can be the plain geometry, so a file of one bank never replaces a calibration. `read_gsas_header` gives these, the flight
   paths and the temperature without reading the points.
10. **Copied, never linked.** The points are converted once and kept in the project. A scan's GSAS files are written into the
    project as `.xye` text with their comments, the temperature and the angle. The scan's reader makes an uncertainty below
    1e-4 equal to 1, so a file with one is refused for a scan.
11. **Folders.** The one folder rule (ADR-0068) takes GSAS files too: a folder of one GSAS type is a scan, and one that also
    holds the patterns in another type is refused as a scan by name. `.raw` files are left out of a folder, because
    diffractometers write binary files of that name.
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
| Link GSAS files | Rejected: a scan and a linked file are read as plain columns by the engine |
