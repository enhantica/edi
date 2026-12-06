---
title: "Rietveld fit: Si, SEPD, Ikeda-Carpenter"
description: >-
  Fit silicon to time-of-flight neutron powder data from SEPD at Argonne, with the Ikeda-Carpenter profile.
---

# Rietveld fit: Si, SEPD, Ikeda-Carpenter

Fit silicon to time-of-flight neutron powder data from SEPD at Argonne, with the Ikeda-Carpenter profile.

The Ikeda-Carpenter profile describes the neutron pulse leaving a moderator: a fast rise (α₀, α₁), a slow decay (β₀)
and a storage term (κ) that mixes the two. It is convolved with a pseudo-Voigt for the instrument and sample widths.

The rise time α₀ + λα₁ (λ the neutron wavelength) and the decay time β₀ are in µs and must lie between 0.001 and
100 000 µs over the whole data range, which covers every moderator. A project outside that range does not load, and a
fit step that leaves it is rejected. A time of exactly 0 still loads, and a fit that frees it starts from a typical
value.
The case [Si on SEPD](../pd-neut-tof_si-sepd/index.md) fits the same data with the Jorgensen-Von Dreele profile, so the
two results can be compared.

The app lists it as **Silicon [Fd-3m] · SEPD @ Argonne**, with the profile named in its description.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-neut-tof_si-sepd_ikeda-carpenter](../../tutorials/pd-neut-tof_si-sepd_ikeda-carpenter.ipynb)
  builds the same project and fits it.

All three read the same files, in `docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/project`.

## The start

21 parameters are free: the cell edge, the isotropic ADP, the Gaussian (σ₀, σ₁) and Lorentzian (γ₁) widths, the TOF
zero offset, the scale and 14 background points. The pulse terms α₀, α₁, β₀ and κ are fixed at FullProf's values, as
in FullProf's own fit of these data: freed together with the widths they trade off against σ₁ and γ₁.

The fit ends with Rwp 6.85 % and reduced χ² 3.51 in 6 iterations; the Jorgensen-Von Dreele case reaches Rwp 6.94 %
with 23 free parameters.

## What is checked

`expected.json` pins edi's own result of this fit. The values are regression pins: they catch a change in the result.
The agreement of the profile with FullProf is checked separately against FullProf's calculated pattern. CI and
`pixi run verify` run this project through `python -m edi` on every pull request, and any value outside its tolerance
fails the build (`tools/checks/cli_projects.py`).

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/PROVENANCE.md).
