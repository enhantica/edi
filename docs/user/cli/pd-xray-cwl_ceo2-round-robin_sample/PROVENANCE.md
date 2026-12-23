# pd-xray-cwl_ceo2-round-robin_sample — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from one file of the round robin and
the instrument file it fits on the standard.

## Sources

| file | what | sha256 |
| --- | --- | --- |
| `lebailbr.xy` | the broadened sample measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3` |
| `data/lemans.irf` | the instrument the builder fits on the standard and saves, which the tutorial loads | `f3bac7b33960c67828f257a6c67a3aa0943db7b8c78341c072f6a4fc4d3a62cb` |

The file is one of the round robin's "representative" patterns, published with D. Balzar et al., J. Appl. Cryst. 37,
911 (2004). Each uncertainty is the square root of its count.

## The model

The builder fits a
copy of [the standard's case](../pd-xray-cwl_ceo2-round-robin/PROVENANCE.md) and saves its instrument as `lemans.irf`
(this case's `data/lemans.irf`, published as `pd-xray-cwl_ceo2-round-robin_sample-lemans`), then loads that file
into this new experiment
before its data, fixed: U, V, W, X, Y, the asymmetry S/L and D/L, the wavelengths, their ratio and the monochromator
are the file's (the `_instrument_file` record lists them). The zero shift and the displacement are not in the file;
this experiment declares no displacement, as the App offers none for a new experiment, and fits its own zero. The
structure starts at a = 5.41 Å, its displacements and the radiation as the standard's.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 13001 | the points of `lebailbr.xy` |
| `n_free` | reference | 15 | this project's declaration |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 13, 2.538481766, 0.06733185865 | `crysta fit --dry` on this project, crysta 9b8b1498a, 2026-12-23; the same with `--fast-descent` |
| `param.microstructure.size_lorentz.value`, `param.microstructure.size_gauss.value` | regression pin | 0.1578431542°, 0.03890683649°² | the same run |
| `param.Ce.adp_iso.value`, `param.O.adp_iso.value` | regression pin | 0.1911438085, 0.2568000519 Å² | the same run |
| `param.pitschke_a.value`, `param.pitschke_b.value` | regression pin | 0.1677901907, 0.1147851085 | the same run |

**The values before.** Until 2026-12-23 the example held B iso at 0.3 and 0.6 Å² and had no roughness, as edi had no
model for it: 11 parameters, reduced χ² 8.478740431. They were recomputed because the roughness and B iso are now free.

**The roughness.** The same data and settings, each row one fit, with the free parameters' uncertainties in brackets:

| Roughness | Start | Reduced χ² | B iso Ce, O (Å²) | a | b |
| --- | --- | --- | --- | --- | --- |
| none | – | 3.017 | −0.236(3), −0.310(20) | – | – |
| Pitschke, this project | 0, 0 | 2.538 | 0.191(15), 0.257(25) | 0.168(8) | 0.115(3) |
| Pitschke | 0.1, 0.05 | 2.538 | 0.191(15), 0.257(25) | 0.168(8) | 0.115(3) |
| Pitschke, fitted from 38° | 0, 0 | 1.970 | −0.03(4), 0.08(5) | −0.09(8) | 0.39(14) |
| Suortti | 0, 0 | 2.560 | 0.039(18), 0.092(27) | 0.2(6) | 0.08(7) |
| Suortti | 0.5, 0.2 | 2.573 | −0.007(15), 0.040(25) | 1.3(2) | −0.14(9) |

The Pitschke model is used because its two coefficients are determined and both starts end alike; the two of Suortti
are not told apart by these data. The roughness improves the fit on this range; that does not prove that
roughness is what weakens the low-angle lines. B iso depends on the range: without the two lowest lines that of Ce
changes its sign and moves by five combined uncertainties. The correlations say why: a with b is 0.960, a
with the scale 0.969 and with B iso of Ce 0.94 and of O 0.61; b with the scale is 0.87 and with the two B iso 0.83 and
0.51. The coefficients describe this pattern and are not a measured roughness. At the fitted pair the lowest line, at
28.5°, keeps 0.747 of its intensity, and the loss would turn round only below 26.5°. The factor agrees with rietx's
`surface_roughness_pitschke` at eight angles within 2·10⁻¹⁶, which checks the formula and not the coefficients.

**The strain stays the standard's.** Freed on these data with the roughness, the Lorentzian strain ends at 0.058 and
the Gaussian at −0.021 (reduced χ² 2.42); the Gaussian alone ends at 0.007 (2.53). A negative width term has no
physical meaning and the Gaussian alone changes the fit little, so the strain stays part of the instrument, as in the
round robin's model.

**The size against the round robin.** The size terms are the size profile's Lorentzian FWHM (Size L, in degrees of
2θ, times 1/cos θ) and the square of its Gaussian FWHM (Size G, times 1/cos²θ). Their integral breadths combine as
the paper's equation 18, β = β_G exp(−k²)/erfc(k) with k = β_L/(√π β_G), and the volume-weighted size is λ/β with β in
radians at cos θ = 1 and λ = 1.54056 Å. This fit gives 227 Å. The paper's Table 4 gives, for Le Mans, D_R = 224 (1) Å
with the strain set to the standard's (this project's model) and 235 (2) Å with a strain term free. The 1 % difference
is within the spread of the instruments in that table (216 Å to 227 Å for the same model). Derived from the pinned
values above by the paper's equations; nothing here is a reference value the check compares.
