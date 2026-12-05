---
title: CeO2 size-strain round robin, annealed standard on the Le Mans diffractometer
description: >-
  The annealed CeO2 of the size-strain round robin, Cu K-alpha doublet with a graphite monochromator: the instrument's
  Caglioti and Lorentzian widths fitted, the calibration the broadened sample's project loads as an instrument file.
---

# CeO2 size-strain round robin, annealed standard on the Le Mans diffractometer

The annealed CeO2 powder of the size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004)), measured
in Le Mans with the Cu Kα doublet and a graphite monochromator in the diffracted beam. Its lines are narrow, so the
widths it gives are the instrument's: U, V, W, X and Y of the TCH pseudo-Voigt, with the scale, the zero, the cell and
a 6-term Chebyshev background, **14 parameters**.

The fitted instrument saved as an instrument file (`lemans.irf`, FullProf's format) is what
[`pd-xray-cwl_ceo2-round-robin`](../pd-xray-cwl_ceo2-round-robin/README.md) loads for the broadened sample.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin_standard/project --dry
```

`--dry` leaves the project unchanged; drop it to write the fitted values back.

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square and Rwp (`tools/checks/cli_projects.py`).
