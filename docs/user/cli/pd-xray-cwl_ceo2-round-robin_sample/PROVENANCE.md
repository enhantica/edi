# pd-xray-cwl_ceo2-round-robin_sample — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from one file of the round robin and
the instrument file it fits on the standard.

## Sources

| file | what | sha256 |
| --- | --- | --- |
| `lebailbr.xy` | the broadened sample measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3` |
| `data/lemans.irf` | the instrument the builder fits on the standard and saves, which the tutorial loads | `6db45e353bc1e4f7fb60b82c32789e550c551fa8e3d5dbcd3cf7a7b29478ec37` |

The file is one of the round robin's "representative" patterns, published with D. Balzar et al., J. Appl. Cryst. 37,
911 (2004). Each uncertainty is the square root of its count.

## The model

The builder fits a
copy of [the standard's case](../pd-xray-cwl_ceo2-round-robin/PROVENANCE.md) and saves its instrument as `lemans.irf`
(this case's `data/lemans.irf`, published as `pd-xray-cwl_ceo2-round-robin_sample-lemans`), then loads that file
into this new experiment
before its data, locked: U, V, W, X, Y, the asymmetry S/L and D/L, the wavelengths, their ratio and the monochromator
are the file's (the `_instrument_file` record lists them). The zero shift and the displacement are not in the file;
this experiment declares no displacement, as the App offers none for a new experiment, and fits its own zero. The
structure starts at a = 5.41 Å, its displacements and the radiation as the standard's.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailbr.xy` |
| `n_free` | reference | 11 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 3, 8.478740431, 0.123073946 | edi `python -m edi fit --dry --report machine`, measured 2026-12-11 |
| `param.microstructure.size_lorentz.value`, `param.microstructure.size_gauss.value` | regression pin | 0.1504720977°, 0.04155327972°² | the same run |

**The strain stays the standard's.** Freed on these data, the Lorentzian strain ends at −0.153 and the Gaussian at
0.085 (reduced χ² 7.91); the Gaussian alone ends at −0.011 (8.47). A negative width term has no physical meaning, so
the strain stays part of the instrument, as in the round robin's model.

**The size against the round robin.** The size terms are the size profile's Lorentzian FWHM (Size L, in degrees of
2θ, times 1/cos θ) and the square of its Gaussian FWHM (Size G, times 1/cos²θ). Their integral breadths combine as
the paper's equation 18, β = β_G exp(−k²)/erfc(k) with k = β_L/(√π β_G), and the volume-weighted size is λ/β with β in
radians at cos θ = 1 and λ = 1.54056 Å. This fit gives 228 Å. The paper's Table 4 gives, for Le Mans, D_R = 224 (1) Å
with the strain set to the standard's (this project's model) and 235 (2) Å with a strain term free. The 2 % difference
is within the spread of the instruments in that table (216 Å to 227 Å for the same model). Derived from the pinned
values above by the paper's equations; nothing here is a reference value the check compares.
