# pd-xray-cwl_ceo2-round-robin_sample — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from the round robin's `lebailbr.xy` (the
broadened sample measured in Le Mans, SHA-256 `60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3`,
13 001 points from 20° to 150° in steps of 0.01°), each uncertainty the square root of its count. The builder fits
the standard of [the round-robin case](../pd-xray-cwl_ceo2-round-robin/PROVENANCE.md) and saves its instrument as
`lemans.irf`, then loads that file into this experiment, locked: U, V, W, X and Y, the wavelengths, their ratio and
the monochromator are the file's (the `_instrument_file` record lists them). The structure, its displacements and the
radiation are the case's.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailbr.xy` |
| `n_free` | reference | 11 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 3, 8.338345265, 0.1220507331 | edi `python -m edi fit --dry --report machine`, measured 2026-12-05 |
| `param.broad_lorentz_size.value`, `param.broad_gauss_size.value` | regression pin | 0.1502228519°, 0.04178070951°² | the same run |

**The size against the round robin.** The size terms are the size profile's Lorentzian FWHM (Size L, in degrees of
2θ, times 1/cos θ) and the square of its Gaussian FWHM (Size G, times 1/cos²θ). Their integral breadths combine as
the paper's equation 18, β = β_G exp(−k²)/erfc(k) with k = β_L/(√π β_G), and the volume-weighted size is λ/β with β in
radians at cos θ = 1 and λ = 1.54056 Å. This fit gives 228 Å, with an integral-breadth ratio β_G/β_L of 0.92. The
paper's Table 4 gives, for Le Mans, D_R = 224 (1) Å with the strain set to the standard's (this project's model: the
standard's own broadening is part of the instrument) and 235 (2) Å with a strain term free, β_G/β_L 1.01. The 2 %
difference is within the spread of the instruments in that table (216 Å to 227 Å for the same model). Derived from
the pinned values above by the paper's equations; nothing here is a reference value the check compares.
