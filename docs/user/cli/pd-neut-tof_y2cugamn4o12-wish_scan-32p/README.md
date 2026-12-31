---
title: Y2CuGaMn4O12 on WISH, a temperature series of four-bank joint fits
description: >-
  A temperature series of Y2CuGaMn4O12 from 1 to 200 K, each point a joint fit of four WISH detector banks, with the atoms and the moments refined in one magnetic structure.
---

# Y2CuGaMn4O12 on WISH, a temperature series of four-bank joint fits

A **series of joint fits** of 32 temperatures, from 1 to 200 K. Each is a joint fit of four pairs of WISH detector banks,
at 58, 90, 122 and 153°. Y<sub>2</sub>CuGaMn<sub>4</sub>O<sub>12</sub> is ferrimagnetic below 115 K, its moments
along *c*, and along *a* it contracts on heating up to that temperature. One structure in the magnetic space group
P4₂/nm′c′ holds the atoms and the moments.

The data are measured. They are described in A. A. Belik, D. D. Khalyavin, Y. Matsushita and K. Yamaura, *Inorg. Chem.*
**61**, 14428 (2022), [doi:10.1021/acs.inorgchem.2c02343](https://doi.org/10.1021/acs.inorgchem.2c02343).

## The linked data

The project holds none of the series' 128 files. It saves where they come from, an entry of the data collection, with
one checksum of the file list ([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)), and edi downloads them,
22.6 MB, into its data cache: the app a few at a time, as a view or a fit needs them, the command line and Python all
before the first fit. The first run needs the network.

## Open it

In the app, open the folder `docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project`, or choose the example in the
examples list. From the command line:

```bash
python -m edi fit docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project --dry
```

Fitting all 32 points takes about six minutes. Every point refines the moments, so above 115 K the moments left
are what the fit finds without magnetic order. The patterns at 1 K and 150 K were counted five and four times longer, so
their chi-square is higher; compare R<sub>wp</sub>.
