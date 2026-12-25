# pd-xray-cwl_ceo2-round-robin_sample — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from one file of the round robin and
the instrument file it fits on the standard.

## Sources

| file | what | sha256 |
| --- | --- | --- |
| `lebailbr.xy` | the broadened sample measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3` |
| `data/lemans.irf` | the instrument the builder fits on the standard and saves, which this project loads | `f3bac7b33960c67828f257a6c67a3aa0943db7b8c78341c072f6a4fc4d3a62cb` |

The file is one of the round robin's "representative" patterns, published with D. Balzar et al., J. Appl. Cryst. 37,
911 (2004). Each uncertainty is the square root of its count.

## The model

A test project: the experiment **sample** and the structure **broadened** of
[the example](../pd-xray-cwl_ceo2-round-robin/PROVENANCE.md), which describes the model, alone and as a single fit.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailbr.xy` |
| `n_free` | reference | 15 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 13, 2.538481766, 0.06733185865 | `crysta fit --dry` on this project, crysta 9b8b1498a, 2026-12-23; the same with `--fast-descent` |
| `param.microstructure.size_lorentz.value`, `param.microstructure.size_gauss.value` | regression pin | 0.1578431542°, 0.03890683649°² | the same run |
| `param.Ce.adp_iso.value`, `param.O.adp_iso.value` | regression pin | 0.1911438085, 0.2568000519 Å² | the same run |
| `param.pitschke_a.value`, `param.pitschke_b.value` | regression pin | 0.1677901907, 0.1147851085 | the same run |

The pins gate drift only. The example's provenance has the comparison of the roughness models and of the size with the
round robin's.
