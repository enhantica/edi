---
title: Joint refinement of SrCo₂Fe₁₆O₂₇
description: Fit three SuperHRPD neutron banks and one synchrotron X-ray pattern with two shared magnetic phases.
---

# Joint refinement of SrCo₂Fe₁₆O₂₇

The project uses the four patterns released by Mørch and Christensen. The neutron banks share the hexaferrite and
spinel moment parameters. The X-ray pattern constrains the nuclear scattering of the same phases. The scale and
profile are set by bank.

Download `in5078sup2.zip` from the paper’s supplementary materials. From the repository root, build a project
directory and evaluate the starting model. [Paper and supplementary materials](https://doi.org/10.1107/S1600576723002133)

```sh
python tools/cli_projects/build_srco2fe16o27_superhrpd.py in5078sup2.zip srco2fe16o27
python -m edi calc srco2fe16o27
python -m edi fit srco2fe16o27 --dry
```

| Pattern            | Released TOPAS Rwp | Edi start Rwp | Edi joint fit Rwp |
| ------------------ | -----------------: | ------------: | ----------------: |
| High-angle neutron |             7.037% |        7.447% |            7.446% |
| 90° neutron        |             3.854% |        4.084% |            4.082% |
| Low-angle neutron  |             4.226% |        5.121% |            5.110% |
| Synchrotron X-ray  |            12.162% |       13.774% |           13.774% |
| Joint              |             6.949% |        7.635% |            7.634% |

The TOF width settings come from fits to the measured patterns. The project includes the quadratic and quartic
Gaussian variance terms, the bank-specific cutoff, and the 12-term Chebyshev background for the 90° bank.
[Data and model provenance](PROVENANCE.md)
