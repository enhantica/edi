# `pd-neut-tof-xray-cwl_srco2fe16o27` -- TOPAS reference

The calculated TOPAS profiles that M. I. Mørch and M. Christensen released with *J. Appl. Cryst.* **56**,
597–602 (2023), in `CIFs/pdCIF_SrCo2Fe16O27.cif` of the CC BY 4.0 supplement.
[Publication and supplement](https://doi.org/10.1107/S1600576723002133)

- **Input:** `in5078sup2.zip`, SHA-256 `bc2d1a0939c5951dabc763f1e67f867efd6843ce9f6d77020bed05f7285029c6`.
- **What each file holds:** the column `_pd_calc_intensity_total` of one pattern, one value per line, in the order
  of the published observations and exactly as printed there. `<pattern>_axis.txt.gz` holds the axis printed beside
  it, `_pd_meas_time_of_flight` or `_pd_meas_2theta_scan`. No file holds a measured intensity.
- **Generator:** `python tools/cli_projects/build_srco2fe16o27_superhrpd.py in5078sup2.zip DIR --topas`.
- **The project compared:** `website/surfaces/docs/assets/lessons/hexaferrite_superhrpd.zip`, the saved joint
  refinement. Its inputs are described in the guide's
  [provenance](../../../../docs/user/guides/srco2fe16o27-joint-refinement/PROVENANCE.md).

## Files (sha256)

- `high_angle.txt.gz` `53ece27595020db521e4c9e31df9fc25ef6ee6b1b9a28938d499530d8c61a638`
- `low_angle.txt.gz` `d92e889c33e96e089ef8d51f76ac513b7e9f2fdec67690494eaa5ac61a78d73e`
- `ninety_degree.txt.gz` `61198d4d87a279358f57be590a88960f702325dfcc9fdc7ea33493d589e37b0d`
- `sxrd.txt.gz` `0064d7958370785d8a3074403e0fd03fac0d7e2059cf4e0734bd4423d2751e6c`
- `high_angle_axis.txt.gz` `c0ce314ee6a189cf6d12aeceac8f7ca9fcbb637c64248361d5def55d68147164`
- `low_angle_axis.txt.gz` `1e35aa87de4ee0ad0dca0f48cd513ce7630582d53c0a8a527fe7b55ed19f02e8`
- `ninety_degree_axis.txt.gz` `34f73bc3be501163b7547907a471aa5db7f2744dcbf3efb9bb5f4db09a33fc10`
- `sxrd_axis.txt.gz` `cd006787c69839c8f73d7f8bb6e2466a62cf5f021d253fddfb25f453eacd5e59`
