# pd-xray-cwl_ceo2-round-robin_standard — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from the round robin's `lebailsh.xy` (the
annealed sample measured in Le Mans, SHA-256 `68f40c76…722f5b`, 13 001 points from 20° to 150° in steps of 0.01°),
each uncertainty the square root of its count. The structure is the round robin's: Fm-3m, a ≈ 5.41 Å, Ce on 4a and
O on 8c, with isotropic displacements fixed at 0.3 and 0.6 Å² (fitted on these laboratory data without an absorption
or roughness term, Ce's goes negative). The instrument is the paper's Table 1: Cu Kα1 and Kα2 at the ratio 0.5 and
a graphite monochromator in the diffracted beam (2θ_M 26.57°).

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailsh.xy` |
| `n_free` | reference | 14 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 3, 10.43902402, 0.1382655931 | edi `python -m edi fit --dry --report machine`, measured 2026-12-05 |

The pins gate drift only.
