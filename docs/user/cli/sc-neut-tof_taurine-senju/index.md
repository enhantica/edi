---
title: "Single-crystal fit: taurine, SENJU"
description: >-
  Fit the amino-sulfonic acid taurine to six time-of-flight neutron single-crystal datasets from SENJU at J-PARC together, each reflection measured at its own wavelength.
---

# Single-crystal fit: taurine, SENJU

Fit the amino-sulfonic acid taurine to six time-of-flight neutron single-crystal datasets from SENJU at J-PARC together, each reflection measured at its own wavelength.

The app lists it as **Taurine [P2₁/c] · SENJU @ J-PARC**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/sc-neut-tof_taurine-senju/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [sc-neut-tof_taurine-senju](../../tutorials/sc-neut-tof_taurine-senju.ipynb) loads this project and works
  through it.

The command line reads the files in `docs/user/cli/sc-neut-tof_taurine-senju/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts away from FullProf's fit: every beta tensor at one small isotropic value, the coordinates to two decimals and the scales rounded, all free. The three diagonal terms of the anisotropic Larson extinction start at rounded values and are fitted; the mixed terms stay at 0.

## Sources

Where the data and the model come from, with the data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/sc-neut-tof_taurine-senju/PROVENANCE.md).
