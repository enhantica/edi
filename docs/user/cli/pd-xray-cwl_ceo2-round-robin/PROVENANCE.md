# pd-xray-cwl_ceo2-round-robin — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from one file of the round robin.

## Sources

| file | what | sha256 |
| --- | --- | --- |
| `lebailsh.xy` | the annealed standard measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `68f40c766077489fc57f0a4de8f3e1ea689645bc8179ccbed8f56878e9722f5b` |

The file is one of the round robin's "representative" patterns, published with D. Balzar et al., J. Appl. Cryst. 37,
911 (2004). Each uncertainty is the square root of its count.

## The model

The structure is the round robin's: Fm-3m, Ce on 4a and O on 8c, displacements fixed at 0.3 and 0.6 Å² (fitted on these
laboratory data without an absorption or roughness term, Ce's goes negative). A standard's cell is known and stays
fixed. The round robin's annealed ceria is not a certified standard, and the paper gives only a ≈ 5.41 Å, so the cell
is an assumed value: the certified a of another ceria, NIST SRM 674b, 5.41153 (30) Å (certificate, Table 3). With a
certified standard the learner fixes its own certificate value.
The instrument is the paper's Table 1: Cu Kα1 and Kα2 at the ratio 0.5 and a graphite monochromator in the
diffracted beam (2θ_M 26.57°). The profile is the TCH pseudo-Voigt with the Finger-Cox-Jephcoat asymmetry; the
background a 6-term Chebyshev polynomial.

## The start

The zero shift, the sample displacement, U, V, W, X, Y, the asymmetry S/L and D/L, the scale and the background are
free: 16 parameters. With the wavelengths known and the cell fixed, the zero and the displacement carry the angle
calibration against that assumed cell. The builder fits a copy of this project and saves its instrument as `lemans.irf`
(the sample case's `data/lemans.irf`, published as `pd-xray-cwl_ceo2-round-robin_sample-lemans`), the file
[the sample case](../pd-xray-cwl_ceo2-round-robin_sample/PROVENANCE.md) loads.

## Expected values

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailsh.xy` |
| `n_free` | reference | 16 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 4, 8.181501932, 0.1223960064 | edi `python -m edi fit --dry --report machine`, measured 2026-12-09 |

With the cell free instead, the same fit gives a = 5.41253 Å and reduced χ² 10.4 without the displacement and the
asymmetry; fixing the cell and adding them is the better calibration. The pins gate drift only.
