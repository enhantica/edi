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
The reflections' intensities are extracted (Le Bail) rather than calculated from these atoms, so a limit of the atoms'
model does not bend the instrument's profile: the Rietveld fit of the same start ends at reduced χ² 8.08.
The instrument is the paper's Table 1: Cu Kα1 and Kα2 at the ratio 0.5 and a graphite monochromator in the
diffracted beam (2θ_M 26.57°). The profile is the TCH pseudo-Voigt with the Finger-Cox-Jephcoat asymmetry; the
background a 6-term Chebyshev polynomial.

## The start

The zero shift, the sample displacement, U, V, W, X, Y, the asymmetry S/L and the background are free: 14 parameters.
D/L is tied to S/L: the Finger-Cox-Jephcoat profile is the same with the two exchanged, so a fit that starts them equal
cannot tell them apart and gives neither an uncertainty. The scale is fixed, since it and the extracted intensities are
one and the same. With the wavelengths known and the cell fixed, the zero and the displacement carry the angle
calibration against that assumed cell. They and the background start from a fit of those three alone, the tutorial's first stage:
a Le Bail fit's end depends on its start, and from a zero start it ends at reduced χ² 4.766. The builder fits a copy of this project and saves its instrument as `lemans.irf`
(the sample case's `data/lemans.irf`, published as `pd-xray-cwl_ceo2-round-robin_sample-lemans`), the file
[the sample case](../pd-xray-cwl_ceo2-round-robin_sample/PROVENANCE.md) loads.

## Expected values

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailsh.xy` |
| `n_free` | reference | 14 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 11, 4.695243532, 0.09272849988 | edi `python -m edi fit --dry --report machine`, measured 2026-12-24 |

The pins gate drift only.

**Re-pinned with the 444 reflection left out of the width check.** It lies at 161° and does not reach the data, which
end at 150°. A trial that gives it no Gaussian width used to be rejected, which stopped the fit early at reduced χ²
4.766675 (6 iterations); such a trial is now allowed. Every reflection in the data keeps a positive Gaussian and
Lorentzian width, but the fitted Gaussian variance reaches zero at 142.4°, just above the last of them. Do not use
this instrument at higher angles.

The sample case keeps the `lemans.irf` of the earlier fit. With the instrument of the present one it ends at reduced χ²
2.5317 instead of 2.5385, and its size terms change by less than 0.1 %.
