# pd-xray-cwl_ceo2-round-robin — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from two files of the round robin.

## Sources

| file | what | sha256 |
| --- | --- | --- |
| `lebailsh.xy` | the annealed standard measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `68f40c766077489fc57f0a4de8f3e1ea689645bc8179ccbed8f56878e9722f5b` |
| `lebailbr.xy` | the broadened sample measured in Le Mans, the same range and step | `60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3` |

The files are the round robin's "representative" patterns, published with D. Balzar et al., J. Appl. Cryst. 37, 911
(2004). Each uncertainty is the square root of its count.

## The model

The structures are the round robin's: Fm-3m, a ≈ 5.41 Å, Ce on 4a and O on 8c, one structure per powder. The
displacements are fixed at 0.3 and 0.6 Å²: fitted on these laboratory data without an absorption or roughness term,
Ce's goes negative. The instrument is the paper's Table 1: Cu Kα1 and Kα2 at the ratio 0.5 and a graphite
monochromator in the diffracted beam (2θ_M 26.57°). The profile is the TCH pseudo-Voigt; the background a 6-term
Chebyshev polynomial.

## The start

The standard's U, V, W, X and Y, its scale, zero and background and the cell of **annealed** are free: 14
parameters. The sample's parameters are fixed: its scale, zero, background and the cell of **broadened** at the values
of the builder's fit of the sample with the instrument file, its widths at the defaults until the instrument file is
loaded, Size L and Size G at 0.1° and 0.03°². The fitting mode is joint, the one the app offers for two experiments.

## Expected values

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 26002 | the points of the two files |
| `n_free` | reference | 14 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 3, 16.79263271, 0.1743117428 | edi `python -m edi fit --dry --report machine`, measured 2026-12-05 |

The reduced chi-square includes the sample, whose widths are not yet the instrument's. The pins gate drift only.
