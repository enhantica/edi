---
title: "Magnetic symmetry-mode fit: Ho₂BaNiO₅, D1B"
description: >-
  Fit the amplitudes of two arms of a propagation-vector star to neutron powder data from D1B.
---

# Magnetic symmetry-mode fit: Ho₂BaNiO₅, D1B

This example fits the nuclear and magnetic reflections of Ho₂BaNiO₅ in a low-temperature D1B
powder pattern. The two propagation vectors of the Immm parent, k₁ = (½, 0, ½) and
k₂ = (−½, 0, ½), give a 2a × b × 2c supercell with magnetic space group P_a2_1/c (BNS 14.80).
The model has six magnetic symmetry-mode amplitudes. Three are fitted: the Ho moment along c and
the Ni moment in the ac plane. The other three stay at 0: the Ho and Ni moments along b, which the pattern
does not show, and the Ho moment along a.

## Run the fit

- **Command line** Run `python -m edi fit docs/user/cli/pd-neut-cwl_ho2banio5-d1b/project --dry`.
- **App** Open **Ho₂BaNiO₅ [P_a2_1/c] · D1B @ ILL** from Examples on the Home page.
- **Python** Open the [symmetry-mode tutorial](../../tutorials/pd-neut-cwl_ho2banio5-d1b.ipynb).

## Fit result

EasyDiffraction gives R<sub>wp</sub> 5.52% and reduced χ² 45.78. FullProf gives R<sub>wp</sub> 5.52% and reduced χ²
46.8 for all 400 points. The main Ho component lies along c and is about 9 μB in both fits.
The [provenance](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-cwl_ho2banio5-d1b/PROVENANCE.md)
lists the fitted coefficients, the conversion to a common domain and the parameters
each program refines.
