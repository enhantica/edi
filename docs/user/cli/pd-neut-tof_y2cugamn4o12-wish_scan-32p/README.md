---
title: Y2CuGaMn4O12 on WISH, a temperature series of four-bank joint fits
description: >-
  A temperature series of Y2CuGaMn4O12 from 1 to 200 K, each point a joint fit of four WISH detector banks, with the crystal and the magnetic structure refined together.
---

# Y2CuGaMn4O12 on WISH, a temperature series of four-bank joint fits

A **series of joint fits** of 32 temperatures, from 1 to 200 K. Each is a joint fit of four pairs of WISH detector banks,
at 58, 90, 122 and 153°. Y<sub>2</sub>CuGaMn<sub>4</sub>O<sub>12</sub> is ferrimagnetic below 115 K, its moments
along *c*, and along *a* it contracts on heating up to that temperature. One structure in the magnetic space group
P4₂/nm′c′ holds the atoms and the moments; the crystal structure it was made from is kept, switched off.

The data are measured. They are described in A. A. Belik, D. D. Khalyavin, Y. Matsushita and K. Yamaura, *Inorg. Chem.*
**61**, 14428 (2022), [doi:10.1021/acs.inorgchem.2c02343](https://doi.org/10.1021/acs.inorgchem.2c02343).

## Open it

In the app, open the folder `docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project`, or choose the example in the
examples list. From the command line:

```bash
python -m edi fit docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project --dry
```

Fitting all 32 points takes about half an hour. Every point refines the moments, so above 115 K the moments left
are what the fit finds without magnetic order.
