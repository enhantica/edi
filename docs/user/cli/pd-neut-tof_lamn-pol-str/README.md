---
title: LaMnO₃ on POLARIS, Stephens strain
description: >-
  LaMnO₃ (Pbnm) against POLARIS time-of-flight neutron powder data, imported from FullProf's lamn_pol_str file with its anisotropic Stephens strain, started at FullProf's own values.
---

# LaMnO₃ on POLARIS, Stephens strain

LaMnO₃ (Pbnm) against time-of-flight neutron powder data from the POLARIS backscattering bank, imported from FullProf's
`lamn_pol_str` file. The phase has anisotropic Stephens strain on time of flight: of the six coefficients its
orthorhombic Laue class allows, S040, S004 and S022 are free, the rest stay at zero. The project starts at every value
of FullProf's `.pcr`, with two changes edi needs, made in FullProf's reference run too: least-squares weighting instead
of FullProf's maximum likelihood, and FullProf's time-of-flight extinction fixed at zero. **29 parameters** are free.

The fit reaches Rwp 3.40 % against FullProf's 3.46 %, and every free value is within 1.2 standard uncertainties of
FullProf's refinement of the same model, the Stephens coefficients in edi's units (FullProf's values times 2 ln 2 · 10⁴).
The guide [Crystallite size and strain](../../guides/crystallite-size-and-strain.md) describes the models.

## Run it

```bash
python -m edi fit docs/user/cli/pd-neut-tof_lamn-pol-str/project --dry
```

`--dry` leaves the project unchanged; drop it to write the fitted values back.

## What is checked

`expected.json` compares the fitted cell, positions, isotropic ADPs, scale, zero shift, peak widths, absorption and the
three Stephens coefficients with FullProf's refinement of the same model (`kind: reference`), and pins edi's convergence
facts (`kind: regression-pin`). CI and `pixi run verify` run this project through `python -m edi`
(`tools/checks/cli_projects.py`). The source of every value is in `PROVENANCE.md`.
