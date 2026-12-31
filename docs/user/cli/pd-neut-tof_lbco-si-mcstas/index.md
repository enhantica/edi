---
title: "Two-phase fit: La₀.₅Ba₀.₅CoO₃ and Si, McStas"
description: >-
  Fit two phases, La₀.₅Ba₀.₅CoO₃ and silicon, to a time-of-flight pattern simulated with McStas.
---

# Two-phase fit: La₀.₅Ba₀.₅CoO₃ and Si, McStas

Fit two phases, La₀.₅Ba₀.₅CoO₃ and silicon, to a time-of-flight pattern simulated with McStas.

The app lists it as **La₀.₅Ba₀.₅CoO₃ [Pm-3m] / Silicon [Fd-3m] · McStas simulation**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-tof_lbco-si-mcstas/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-neut-tof_lbco-si-mcstas](../../tutorials/pd-neut-tof_lbco-si-mcstas.ipynb) loads this project and works through it.

The command line reads the files in `docs/user/cli/pd-neut-tof_lbco-si-mcstas/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts the way your own measurement would: zero shift 0, a flat background, and the cells, scales, profile terms and the B<sub>iso</sub> of Co and O away from their fitted values. As in diffraction-lib's tutorial, the zero shift stays fixed, and so do the B<sub>iso</sub> of La and Ba at 0.2 Å² and of Si at 0.89 Å².

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-tof_lbco-si-mcstas/PROVENANCE.md).
