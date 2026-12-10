---
title: "A sample with an instrument file: CeO₂ size-strain round robin, laboratory X-ray"
description: >-
  The nanocrystalline CeO₂ of the size-strain round robin with the instrument loaded, locked, from the Le Mans
  instrument file: only the sample's size terms, the scale, the zero, the cell and the background are fitted.
---

# A sample with an instrument file: CeO₂ size-strain round robin, laboratory X-ray

Lesson 3.17, the second part of the round robin's lessons, what a user does with the instrument file: the broadened CeO₂ powder of the
size-strain round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004)) measured in Le Mans, with the instrument
from `lemans.irf`. The file is the one [the standard's case](../pd-xray-cwl_ceo2-round-robin/index.md) exports; it
runs on its own, as the collection holds that file with this case, as `pd-xray-cwl_ceo2-round-robin_sample-lemans`.
The instrument is locked: a fit leaves it as
the file gives it. Size L and Size G are free with the scale, the zero, the cell and the background,
**11 parameters**.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project --dry
```

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square, Rwp and the two size terms (`tools/checks/cli_projects.py`). The size they give
is compared with the round robin's in `PROVENANCE.md`.
