---
title: "A sample with an instrument file: CeO₂ size-strain round robin, laboratory X-ray"
description: >-
  The nanocrystalline CeO₂ of the size-strain round robin with the instrument loaded from the Le Mans
  instrument file: only the sample's size terms, atomic displacements and surface roughness, the scale, the zero,
  the cell and the background are fitted.
---

# A sample with an instrument file: CeO₂ size-strain round robin, laboratory X-ray

Lesson 3.17, the second part of the round robin's lessons, what a user does with the instrument file: the broadened CeO₂ powder of the
size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004)) measured in Le Mans, with the instrument
from `lemans.irf`. The file is the one [the standard's case](../pd-xray-cwl_ceo2-round-robin/index.md) exports; it
runs on its own, as the collection holds that file with this case, as `pd-xray-cwl_ceo2-round-robin_sample-lemans`.
The instrument is fixed: a fit leaves it as
the file gives it. Size L and Size G are free with the scale, the zero, the cell, the background, the B iso of Ce and
O and the two coefficients of the surface roughness, **15 parameters**.

The sample is a flat plate in reflection, and its low-angle lines are weaker than the model gives without a roughness.
Fitted without one, B iso takes up that loss and goes negative, −0.24 Å² for Ce and −0.31 Å² for O, at a reduced χ² of
3.02. With the Pitschke model both are positive, 0.19 Å² and 0.26 Å², at 2.54. Read them with care: B iso and the
roughness act on the same angular trend, and the values depend on the fitted range. Fitted from 38°, without
the two lowest reflections, B iso of Ce is −0.03(4) Å². [Surface roughness](../../guides/surface-roughness.md) explains the models.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project --dry
```

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square, Rwp, the two size terms, the two B iso and the two roughness coefficients
(`tools/checks/cli_projects.py`). The size they give
is compared with the round robin's in `PROVENANCE.md`.
