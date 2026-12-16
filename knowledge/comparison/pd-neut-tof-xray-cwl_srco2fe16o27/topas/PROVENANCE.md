# `pd-neut-tof-xray-cwl_srco2fe16o27` -- TOPAS reference

The calculated TOPAS profiles that M. I. Mørch and M. Christensen released with *J. Appl. Cryst.* **56**,
597–602 (2023), in `CIFs/pdCIF_SrCo2Fe16O27.cif` of the CC BY 4.0 supplement.
[Publication and supplement](https://doi.org/10.1107/S1600576723002133)

- **Input:** `in5078sup2.zip`, SHA-256 `bc2d1a0939c5951dabc763f1e67f867efd6843ce9f6d77020bed05f7285029c6`.
- **What each file holds:** the column `_pd_calc_intensity_total` of one pattern, one value per line, in the order
  of the published observations and exactly as printed there.
- **Generator:** `python tools/cli_projects/build_srco2fe16o27_superhrpd.py in5078sup2.zip DIR --topas`.
- **The project compared:** `website/surfaces/docs/assets/lessons/hexaferrite_superhrpd.zip`, the saved joint
  refinement. Its inputs are described in the guide's
  [provenance](../../../../docs/user/guides/srco2fe16o27-joint-refinement/PROVENANCE.md).

## Files (sha256)

- `high_angle.txt.gz` `53ece27595020db521e4c9e31df9fc25ef6ee6b1b9a28938d499530d8c61a638`
- `low_angle.txt.gz` `d92e889c33e96e089ef8d51f76ac513b7e9f2fdec67690494eaa5ac61a78d73e`
- `ninety_degree.txt.gz` `61198d4d87a279358f57be590a88960f702325dfcc9fdc7ea33493d589e37b0d`
- `sxrd.txt.gz` `0064d7958370785d8a3074403e0fd03fac0d7e2059cf4e0734bd4423d2751e6c`
