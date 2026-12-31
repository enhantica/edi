---
title: "Size and strain fit: LaMnO₃, 3T2"
description: >-
  LaMnO₃ (Pbnm) against 3T2 constant-wavelength neutron powder data, imported from FullProf's lamn_str example with its anisotropic Stephens strain, started at FullProf's own values.
---

# Size and strain fit: LaMnO₃, 3T2

LaMnO₃ (Pbnm) against constant-wavelength neutron powder data from 3T2 at LLB, imported from FullProf's `lamn_str`
example. The phase has anisotropic Stephens strain: of the six coefficients its orthorhombic Laue class allows, S040
is free, the rest stay at zero. The project starts the way your own measurement would: zero shift 0, a flat
background at 0, B<sub>iso</sub> 0.5 on every site, coordinates to two decimals and no size or strain broadening. Two settings
differ from FullProf's `.pcr`, in FullProf's reference run too: least-squares weighting instead of FullProf's maximum likelihood, and the
Bérar-Baldinozzi asymmetry fixed at zero, which edi does not pair with this profile. **27 parameters** are free.

The fit reaches R<sub>wp</sub> 6.25 %, as FullProf's does, and S040 1629(209) against FullProf's 1634(212) in edi's units
(FullProf's value times 2 ln 2 · 10⁴). The cell lengths are each about one standard uncertainty from FullProf's,
moving with the zero shift they correlate with. The guide
[Crystallite size and strain](../../guides/crystallite-size-and-strain.md) describes the models.

## Run it

```bash
python -m edi fit docs/user/cli/pd-neut-cwl_lamn-3t2/project --dry
```

`--dry` leaves the project unchanged; drop it to write the fitted values back.

## What is checked

`expected.json` compares the fitted cell, positions, isotropic ADPs and the Stephens coefficient S040 with FullProf's
refinement of the same model (`kind: reference`), and pins edi's convergence facts (`kind: regression-pin`). CI and
`pixi run verify` run this project through `python -m edi` (`tools/checks/cli_projects.py`). The source of every value
is in `PROVENANCE.md`.
