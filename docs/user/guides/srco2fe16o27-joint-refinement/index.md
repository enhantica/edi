---
title: Joint refinement of SrCo₂Fe₁₆O₂₇
description: Fit three SuperHRPD neutron banks and one synchrotron X-ray pattern for a hexaferrite and spinel mixture.
---

# Joint refinement of SrCo₂Fe₁₆O₂₇

The project uses the four patterns released by Mørch and Christensen. The neutron banks share the hexaferrite and
spinel cells and magnetic moments. The synchrotron pattern uses separate cells to account for the difference in
sample temperature. The published atomic coordinates, occupancies and displacement parameters stay fixed.
Each pattern has its own profile, background and phase scales.

Download `in5078sup2.zip` from the paper’s supplementary materials. From the repository root, build a project
directory and calculate the starting model. [Paper and supplementary materials](https://doi.org/10.1107/S1600576723002133)

```sh
python tools/cli_projects/build_srco2fe16o27_superhrpd.py in5078sup2.zip srco2fe16o27
python -m edi calc srco2fe16o27
```

| Pattern            | Released TOPAS R<sub>wp</sub> | Edi start R<sub>wp</sub> |
| ------------------ | -----------------: | ------------: |
| High-angle neutron |             7.037% |        6.871% |
| 90° neutron        |             3.854% |        3.858% |
| Low-angle neutron  |             4.226% |        4.985% |
| Synchrotron X-ray  |            12.162% |       11.224% |
| Joint              |             6.949% |        6.649% |

The synchrotron model uses a fitted 20-knot background, axial divergence and a mild c-axis preferred orientation
for the hexaferrite. The three TOF banks have separate effective widths and numerical peak cutoffs. The 90° bank
uses a 12-term Chebyshev background. [Data and model provenance](PROVENANCE.md)

The example starts with the saved model from a simultaneous refinement that converged in 5 accepted iterations.

To refine the selected shared and per-pattern parameters together, run `python -m edi fit srco2fe16o27 --stream`.
The fit uses all 173,149 observations and reports accepted iterations as it runs.
