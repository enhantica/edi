---
title: Sucrose on 11-BM, Pawley
description: >-
  Sucrose measured with synchrotron X-rays as a Pawley fit: a structure with only its cell and space group, one fitted intensity per reflection, and the cell, zero, peak profile, asymmetry and background.
---

# Sucrose on 11-BM, Pawley

Sucrose at 100 K, measured on 11-BM at a wavelength of 0.413259 Å and fitted with a structure that has only a cell and
a space group, `P 1 21 1`, and no atoms. Its calculation method is Pawley (`_structure.calc_method pawley`): every
reflection's intensity is a fitted parameter with its own s.u. The fit also varies the cell, the 2θ zero, W, X, Y, the
axial asymmetry and the 19 background points.

This is how a Pawley fit is used before a structure is known: to check the cell and space group, and to extract
intensities for structure solution. The scale cannot be fitted under Pawley, so it stays at 1. See the
[Rietveld, Le Bail and Pawley](../../guides/rietveld-le-bail-and-pawley.md) guide.

The project opens a little off: its cell is moved by about 0.001 Å, and the reflections start from the intensities of an
earlier fit, to three figures.

The peak profile starts from the values of `data/11bmb_8716.prm`, the general file 11-BM sends with a scan: its profile
was fitted to LaB6 in February 2009. It is a start and not the resolution of this measurement of July 2012, whose peaks
are narrower between 3° and 12°. So the project does not hold it as its instrument file.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_sucrose-11bm/project --dry
```

`--dry` leaves the project unchanged; drop it to write the fitted values and the extracted intensities back. The fit
takes a few seconds.

## What is checked

FullProf has no Pawley mode, so `expected.json` takes FullProf's Le Bail fit of the same pattern and start as its
reference: the number of points, R<sub>wp</sub> within 10 %, the cell lengths within 0.0002 Å and β within 0.0003°.
The details are in `PROVENANCE.md`.
