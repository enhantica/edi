---
title: "Magnetic structure with two propagation vectors: CeB₆, D20"
description: >-
  CeB₆ below 2.3 K, ordered with the propagation vectors (¼, ¼, 0) and (¼, ¼, ½), fitted as the commensurate
  magnetic structure P_abam to a D20 difference pattern that holds only the magnetic peaks.
---

# Magnetic structure with two propagation vectors: CeB₆, D20

CeB₆ orders antiferromagnetically below 2.3 K. Its magnetic peaks index with two propagation vectors of the cubic
cell, k₁ = (¼, ¼, 0) and k₂ = (¼, ¼, ½). Together they give a commensurate structure in a cell four times longer
along a and b and twice as long along c, 32 cubic cells in all. This project describes it by the magnetic space group
P_abam (BNS 55.360) in that cell, which `python -m edi magnetic add --parameters modes` finds from the cubic parent
and the two vectors.
The cerium atoms fall on two orbits, each with its moment along (−1, 1, 0). One symmetry-mode amplitude sets the size on each orbit.

The data are D20 (ILL) patterns at 0.06 K and at 3.8 K, subtracted, so the nuclear peaks cancel and only the
magnetic ones remain. They are one of FullProf's examples, `cedif4rf`, where FullProf fits the same order as four
Fourier waves.

The app lists it as **CeB₆ [P_abam] · D20 @ ILL**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_ceb6-d20/project --dry` (fits without writing
  back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page. The structure view draws each cerium moment as an arrow.
- **Python:** the tutorial [pd-neut-cwl_ceb6-d20](../../tutorials/pd-neut-cwl_ceb6-d20.ipynb) builds the
  same model from the collection and fits it.

All three read the same files, in `docs/user/cli/pd-neut-cwl_ceb6-d20/project`.

## The start

The fit refines two mode amplitudes, which start with My = 0.2 μB on each Ce orbit, and the pseudo-Voigt
mixing η, starting at 0.3. The instrument values are FullProf's: the wavelength, the zero shift, the
Gaussian widths U, V and W, the Bérar–Baldinozzi asymmetry and the cylinder absorption μR 0.581. The background is
FullProf's 17 points.

The scale is fixed. In a pattern of magnetic peaks only, the scale and the size of the moments change the
intensities in the same way, so one of them has to be known. It is FullProf's scale, divided by 32² because edi
scales per magnetic cell and FullProf per cubic cell. The moments then come out in Bohr magnetons.

## The result

The amplitude fit reaches Rwp 3.95% and reduced χ² 2.39. The refined amplitudes are about
−0.85 and −1.08 μB, giving My of about 0.30 μB on Ce_2 and 0.38 μB on Ce_1. FullProf's
Fourier fit gives My of 0.302(4) and 0.383(4) μB on the same representatives, Rwp 3.97%
and reduced χ² 2.41.

## Sources

Where the data and the model come from:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-cwl_ceb6-d20/PROVENANCE.md).
