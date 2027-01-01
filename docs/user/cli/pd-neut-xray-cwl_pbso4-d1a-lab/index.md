---
title: "Joint fit: PbSO₄, neutron and X-ray"
description: >-
  Fit PbSO₄ to two patterns at once, the Rietveld round robin's neutron pattern from D1A at ILL and its laboratory X-ray pattern: one structure, two experiments.
---

# Joint fit: PbSO₄, neutron and X-ray

Fit PbSO₄ to two patterns at once, the Rietveld round robin's neutron pattern from D1A at ILL and its laboratory X-ray pattern: one structure, two experiments.

The app lists it as **PbSO₄ [Pnma] · D1A @ ILL and laboratory X-ray**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-neut-xray-cwl_pbso4-d1a-lab](../../tutorials/pd-neut-xray-cwl_pbso4-d1a-lab.ipynb) loads this project and works through it.

The command line reads the files in `docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts the way your own measurement would: zero shift 0, profile terms to one significant figure, B<sub>iso</sub> 0.5 on every site, coordinates to two decimals, a flat background and the scale to one significant figure.

In the laboratory pattern the Gaussian widths U and V are fixed at 0, and W, X and Y are fitted. The neutron wavelength is fitted too, because the X-ray wavelength is known well and sets the scale of the cell.

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/PROVENANCE.md).
