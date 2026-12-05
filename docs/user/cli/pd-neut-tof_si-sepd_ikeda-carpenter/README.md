---
title: Si on SEPD, Ikeda-Carpenter
description: >-
  Si against SEPD (Argonne) time-of-flight neutron powder data with the Ikeda-Carpenter profile: 21 parameters — the cell edge, the isotropic ADP, the Gaussian (σ₀, σ₁) and Lorentzian (γ₁) widths, the TOF zero offset, the scale and 14 background points.
---

# Si on SEPD, Ikeda-Carpenter

Si against SEPD (Argonne) time-of-flight neutron powder data with the Ikeda-Carpenter profile: 21 parameters — the cell edge, the isotropic ADP, the Gaussian (σ₀, σ₁) and Lorentzian (γ₁) widths, the TOF zero offset, the scale and 14 background points.

The moderator pulse terms α₀, α₁, β₀ and κ are fixed at FullProf's values, as in FullProf's own fit of these data: freed together with the widths they trade off against σ₁ and γ₁. The sibling project [`pd-neut-tof_si-sepd_start-2`](../pd-neut-tof_si-sepd_start-2/README.md) fits the same data with the Jorgensen-Von Dreele profile.

## Run it

```bash
python -m edi fit docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/project --dry
```

`--dry` leaves the project unchanged; drop it to write the fitted values
back. Add `--report machine --verbosity full` for the versioned `key=value` record the checks
read.

## What is checked

`expected.json` pins edi's own result of this fit. The values are regression pins: they catch a change in the result, and the agreement of the profile with FullProf is checked separately against FullProf's calculated pattern.

CI and `pixi run verify` run this project through `python -m edi` on every pull request, and any value outside its tolerance fails the build (`tools/checks/cli_projects.py`).
