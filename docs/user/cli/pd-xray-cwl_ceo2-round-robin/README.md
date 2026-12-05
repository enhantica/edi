---
title: CeO2 size-strain round robin, broadened sample with the Le Mans instrument file
description: >-
  The nanocrystalline CeO2 of the size-strain round robin with the instrument loaded, locked, from the file fitted on
  the annealed standard: only the sample's Lorentzian and Gaussian size terms, the scale, the zero, the cell and the
  background are fitted.
---

# CeO2 size-strain round robin, broadened sample with the Le Mans instrument file

The broadened CeO2 powder of the size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004)),
measured in Le Mans on the same diffractometer as
[the annealed standard](../pd-xray-cwl_ceo2-round-robin_standard/README.md). The instrument comes from `lemans.irf`,
the standard's fitted widths saved as an instrument file, and is locked: a fit leaves it as the file gives it. The
sample's size terms, Size L and Size G, are free with the scale, the zero, the cell and the background,
**11 parameters**.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin/project --dry
```

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square, Rwp and the two size terms (`tools/checks/cli_projects.py`). The size they give
is compared with the round robin's in `PROVENANCE.md`.
