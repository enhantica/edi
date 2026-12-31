---
title: "Single-crystal fit: Tb₂Ti₂O₇, HEiDi"
description: >-
  Fit the pyrochlore Tb₂Ti₂O₇ to constant-wavelength neutron single-crystal data from HEiDi at MLZ, with anisotropic displacements and Becker-Coppens extinction.
---

# Single-crystal fit: Tb₂Ti₂O₇, HEiDi

Fit the pyrochlore Tb₂Ti₂O₇ to constant-wavelength neutron single-crystal data from HEiDi at MLZ, with anisotropic displacements and Becker-Coppens extinction.

The app lists it as **Tb₂Ti₂O₇ [Fd-3m] · HEiDi @ MLZ (FRM II)**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [sc-neut-cwl_tb2ti2o7-heidi](../../tutorials/sc-neut-cwl_tb2ti2o7-heidi.ipynb) loads this project and works
  through it.

The command line reads the files in `docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

The project starts from rough values: anisotropic displacements at a small isotropic-equivalent value, the free O1 x at 0.33, mixed Becker-Coppens extinction with a crystal radius of 3 mm and the domain radius (from 2.9 μm) and mosaic spread (from 3000) free, and a rounded scale.

## Sources

Where the data and the model come from, with the data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/PROVENANCE.md).
