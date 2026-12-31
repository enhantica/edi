---
title: "Joint fit: ferrite and austenite, BEER"
description: >-
  Calibrate the BEER instrument at ESS with two McStas-simulated banks of a ferrite and austenite duplex steel, fitted together: each bank has its own zero and resolution.
---

# Joint fit: ferrite and austenite, BEER

Calibrate the BEER instrument at ESS with two McStas-simulated banks of a ferrite and austenite duplex steel, fitted together: each bank has its own zero and resolution.

The app lists it as **Ferrite [Im-3m] / Austenite [Fm-3m] · BEER @ ESS**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-tof_ferrite-austenite-beer/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-neut-tof_ferrite-austenite-beer](../../tutorials/pd-neut-tof_ferrite-austenite-beer.ipynb) loads this project and works through it.

The command line reads the files in `docs/user/cli/pd-neut-tof_ferrite-austenite-beer/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts the way your own measurement would: zero shift 0, profile terms to one significant figure, B<sub>iso</sub> 0.5 on both sites, a flat background and rounded scales. The cells and the DIFC are fixed: this is a calibration.

The pattern is simulated, and its intensities fall with decreasing d like a displacement of B<sub>iso</sub> about 1.7 Å², five times that of iron at room temperature. The fit of B<sub>iso</sub> only takes this up; it is not a property of steel.

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-tof_ferrite-austenite-beer/PROVENANCE.md).
