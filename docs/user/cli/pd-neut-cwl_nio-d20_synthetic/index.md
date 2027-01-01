---
title: "Type IV magnetic structure: NiO, simulated pattern"
description: >-
  The antiferromagnet NiO in the Type IV magnetic space group C_c 2/c, fitted to a constant-wavelength neutron powder
  pattern that edi simulated for a D20-like instrument, with counting noise added.
---

# Type IV magnetic structure: NiO, simulated pattern

NiO orders antiferromagnetically below 523 K with the propagation vector k = (½, ½, ½) of its face-centred cubic cell.
The magnetic cell doubles each cubic axis, and the magnetic space group is C_c 2/c (BNS 15.90), a Type IV group: half
of its centring translations are followed by time reversal. The Ni moment is tied to the form (My, My, Mz). A powder
pattern hardly tells its direction in this cubic cell, so a constraint, Mz = −2 My, holds the published direction
(1, 1, −2) and the fit finds the size alone.

The pattern is **simulated**: edi calculated it from the published structure on a D20-like instrument (wavelength
1.87 Å) and added counting noise with a fixed seed. Because the generating values are known, the fit can be checked
against them. `PROVENANCE.md` gives every generating value.

The app lists it as **NiO [C_c2/c] · simulated**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project --dry` (fits without
  writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page. The structure view draws each nickel moment as an arrow.
- **Python:** the tutorial [pd-neut-cwl_nio-d20_synthetic](../../tutorials/pd-neut-cwl_nio-d20_synthetic.ipynb) builds
  the same project from the collection and fits it.

The command line reads the files in `docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project`.
The app and the Python tutorial load the example from the published data collection, which still has its earlier start.

## The start

Three values start away from the ones the pattern was calculated from, and only those are free: the scale (0.12
instead of 0.1), the moment (My 0.6 instead of 0.78 μB, with Mz = −2 My) and the Gaussian width W
(0.49 instead of 0.41). The fit ends with reduced χ² 1.05, the scale 0.0998(3), W 0.4093(7) and the moment
(0.777(6), 0.777(6), −1.554(12)) μB, within one standard uncertainty of the generating values.

## Sources

Where the model comes from and how the pattern was made:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-cwl_nio-d20_synthetic/PROVENANCE.md).
