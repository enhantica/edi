---
title: "Rietveld fit: Si, SEPD"
description: >-
  Fit silicon to time-of-flight neutron powder data from SEPD at Argonne, with the Jorgensen-Von Dreele profile.
---

# Rietveld fit: Si, SEPD

Fit silicon to time-of-flight neutron powder data from SEPD at Argonne, with the Jorgensen-Von Dreele profile.

Lesson 3.14 refits the same data with the Ikeda-Carpenter profile, so the two results can be compared.

The app lists it as **Silicon [Fd-3m] · SEPD @ Argonne**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-tof_si-sepd/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-neut-tof_si-sepd](../../tutorials/pd-neut-tof_si-sepd.ipynb) loads this project and works through it.

The command line reads the files in `docs/user/cli/pd-neut-tof_si-sepd/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts the way your own measurement would: zero shift 0, profile terms to one significant figure, B<sub>iso</sub> 0, a flat background and a rounded scale. The instrument's d-to-TOF calibration (DIFC, DIFA) is the measured one, fixed.

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-tof_si-sepd/PROVENANCE.md).
