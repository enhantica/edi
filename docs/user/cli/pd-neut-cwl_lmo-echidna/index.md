---
title: "Rietveld fit: LiNiO₂, ECHIDNA"
description: >-
  Fit the layered oxide LiNiO₂ to constant-wavelength neutron powder data from ECHIDNA at ANSTO. Li and Ni mix between two sites, held to full occupancy by constraints, and the profile has Finger-Cox-Jephcoat asymmetry.
---

# Rietveld fit: LiNiO₂, ECHIDNA

Fit the layered oxide LiNiO₂ to constant-wavelength neutron powder data from ECHIDNA at ANSTO. Li and Ni mix between two sites, held to full occupancy by constraints, and the profile has Finger-Cox-Jephcoat asymmetry.

The app lists it as **LiNiO₂ [R-3m] · ECHIDNA @ ANSTO**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_lmo-echidna/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-neut-cwl_lmo-echidna](../../tutorials/pd-neut-cwl_lmo-echidna.ipynb) loads this project and works through it.

The command line reads the files in `docs/user/cli/pd-neut-cwl_lmo-echidna/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts the way your own measurement would: zero shift 0, profile terms to one significant figure, B<sub>iso</sub> 0.5 on every site, coordinates to two decimals, a flat background and the scale to one significant figure. The background is a six-term Chebyshev series. 5 % of the Ni starts on the Li site, and the exchange is fitted. The two asymmetry terms share one value, which starts at 0 and is fitted, and so is the crystallite size.

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-cwl_lmo-echidna/PROVENANCE.md).
