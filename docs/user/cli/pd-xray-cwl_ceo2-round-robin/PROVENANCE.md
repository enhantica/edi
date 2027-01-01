# pd-xray-cwl_ceo2-round-robin — provenance

**Built, not copied**, by `tools/cli_projects/build_ceo2_round_robin.py` from two files of the round robin and the
instrument file it fits on the first.

## Sources

| file | what | sha256 |
| --- | --- | --- |
| `lebailsh.xy` | the annealed standard measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `68f40c766077489fc57f0a4de8f3e1ea689645bc8179ccbed8f56878e9722f5b` |
| `lebailbr.xy` | the broadened sample measured in Le Mans: 13 001 points, 20° to 150° in steps of 0.01° | `60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3` |
| `data/lemans.irf` | the instrument the builder fits on the standard and saves, which the sample loads | `f22732b3d220c9051fc5808d5bc47c1ca358c40f54a28fd1d54e4ea6a0c8f11f` |

Both patterns are "representative" patterns of the round robin, published with D. Balzar et al., J. Appl. Cryst. 37,
911 (2004). Each uncertainty is the square root of its count.

Until 2026-12-24 the standard and the sample were two examples. Their models are unchanged here, their starts are new, and
each experiment ends at the values of its own project.

## The standard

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

The zero shift, the sample displacement, W, X, Y, the asymmetry S/L and the background are free: 12 parameters. U and V
are fixed at 0.
D/L is tied to S/L: the Finger-Cox-Jephcoat profile is the same with the two exchanged, so a fit that starts them equal
cannot tell them apart and gives neither an uncertainty. The scale is fixed, since it and the extracted intensities are
one and the same. With the wavelengths known and the cell fixed, the zero and the displacement carry the angle
calibration against that assumed cell. The builder fits the standard and saves its instrument as `lemans.irf`
(`data/lemans.irf`, published as `pd-xray-cwl_ceo2-round-robin-lemans`), the file the sample loads.

## The sample

The builder loads `lemans.irf` into a new experiment
before its data, fixed: U, V, W, X, Y, the asymmetry S/L and D/L, the wavelengths, their ratio and the monochromator
are the file's (the `_instrument_file` record lists them). The zero shift and the displacement are not in the file;
this experiment declares no displacement, as the App offers none for a new experiment, and fits its own zero. The
structure's displacements start at the standard's, and the radiation is the same. 15 parameters are free.

## The start

Both patterns open a little off, and Fit brings them to the data. The starts are to one significant figure, and the
backgrounds flat:

| | standard | sample |
| --- | --- | --- |
| zero shift | −0.03° | 0.05° |
| sample displacement | 0.03° | – |
| U, V, W | 0 and 0, fixed, 0.002°² | the file's, fixed |
| X, Y | 0.05, 0.02° | the file's, fixed |
| cell | 5.41153 Å, fixed | 5.41 Å |
| scale | fixed | 0.007 |
| Size L, Size G | – | 0.1°, 0.03°² |
| Pitschke a, b | – | 0.1, 0.05 |
| peak shift, in peak widths | 0.18 | 0.18 |
| calculated peak width over the fitted one | 0.63 | 0.87 |
| reduced χ² at the start | 149.4 | 84.2 |
| reduced χ² after the fit | 4.65 | 2.54 |

Over the app's other examples the median of the start's reduced χ² over the fit's is 34, and of the peak shift, where
there is one, 0.13 of a width. Here they are 32 and 33, and 0.18.

The standard's experiment holds the 18 extracted intensities of its fit. Without them a Le Bail pattern is drawn from the
atoms at a scale that means nothing, and the example opened at a reduced χ² of 1.6·10⁷.

A Le Bail fit's end depends a little on its start: most starts like this one end between 4.65 and 4.77. This one was
chosen because Fit and Auto fit both end near the value the standard's own example had. Auto fit frees the same 29
parameters and ends at 4.692 and 2.541. The sample's end does not depend on its start. Its roughness starts away from 0
because Auto fit frees B iso before a and b: from 0 the B iso of Ce goes negative there, stays fixed and the fit ends at
2.552.

## Expected values

Each experiment is fitted independently. The whole-run reduced χ² divides the sum of squared residuals in
units of the measurement uncertainty by 26,002 − 29. Rwp takes the square root of that same residual sum
divided by the sum of squared observations in those units. Both sums give each experiment its own measured
uncertainties, with no joint bank weights.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 26002 | the points of `lebailsh.xy` and `lebailbr.xy` |
| `n_free` | reference | 29 | this project's declaration, 14 and 15 |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | 10, 3.596209081, 0.08064256741 | Pooled residual sum 93404.33846769 and observation norm 14362775 |
| `bank.standard.chi_square`, `bank.standard.rwp` | regression pin | 60439.61426, 0.09231889426 | standard profile, observation norm 7091539 |
| `bank.sample.chi_square`, `bank.sample.rwp` | regression pin | 32964.72421, 0.06733185865 | sample profile, observation norm 7271236 |
| `param.sample.microstructure.size_lorentz.value`, `param.sample.microstructure.size_gauss.value` | regression pin | 0.1578431467°, 0.03890683172°² | unchanged sample pins from the original run |
| `param.sample.Ce.adp_iso.value`, `param.sample.O.adp_iso.value` | regression pin | 0.1911388685, 0.256795159 Å² | the same run |
| `param.sample.pitschke_a.value`, `param.sample.pitschke_b.value` | regression pin | 0.1677879476, 0.1147844967 | the same run |

The original comparison run (`python -m edi fit --dry --report machine --verbosity full`, crysta d97908ca4,
2026-12-24) took 19 iterations, with pooled reduced χ² 3.615888599 and Rwp 0.08086291634. The pins gate drift only.

**The two examples before.** The same program fits the two projects this one replaces to:

| Experiment | Free | Reduced χ² before | here | Rwp before | here |
| --- | --- | --- | --- | --- | --- |
| standard | 14 | 4.690886 | 4.653855 | 9.269 % | 9.232 % |
| sample | 15 | 2.538482 | 2.538482 | 6.733 % | 6.733 % |

Every parameter of the sample is the same within 0.001 s.u. The Gaussian peak width of the standard now ends at its limit
near 0 at the highest angles: V moves by 6 s.u. from the fit before, and the fit takes 10 iterations instead of 19.
The standard's example had pinned 4.695244: crysta's Le Bail step has since changed, and the extracted
intensities now follow each step of the parameters.

**The 444 reflection is left out of the width check.** It lies at 161° and does not reach the data, which
end at 150°. A trial that gives it no Gaussian width used to be rejected, which stopped the fit early at reduced χ²
4.766675 (6 iterations); such a trial is now allowed. Every reflection in the data keeps a positive Gaussian and
Lorentzian width, but the fitted Gaussian variance reaches zero at 142.4°, just above the last of them. In
this fit the Gaussian FWHM is 0.033° and the Lorentzian 0.021° at 111 (28.5°), and 0.010° and 0.146° at 622 (141.5°),
the last reflection in the data. Do not use this instrument at higher angles.

The sample keeps the `lemans.irf` of the earlier fit. With the instrument of a fit from the present program it ends at reduced χ²
2.5315 instead of 2.5385, its size terms change by 0.1 % and the size stays 227 Å.

**The values before.** Until 2026-12-23 the sample held B iso at 0.3 and 0.6 Å² and had no roughness, as edi had no
model for it: 11 parameters, reduced χ² 8.478740431. They were recomputed because the roughness and B iso are now free.

**The roughness.** The same data and settings, each row one fit, with the free parameters' uncertainties in brackets:

| Roughness | Start | Reduced χ² | B iso Ce, O (Å²) | a | b |
| --- | --- | --- | --- | --- | --- |
| none | – | 3.017 | −0.236(3), −0.310(20) | – | – |
| Pitschke | 0, 0 | 2.538 | 0.191(15), 0.257(25) | 0.168(8) | 0.115(3) |
| Pitschke, this project | 0.1, 0.05 | 2.538 | 0.191(15), 0.257(25) | 0.168(8) | 0.115(3) |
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

**The instrument file against the standard.** With U, V, W, X, Y, S/L and D/L held at the values of `lemans.irf`, and
the zero shift, the displacement and the background free, the standard ends at reduced χ² 4.76, against 4.65 with them
free (Rwp 9.34 % and 9.23 %). One Voigt doublet was fitted to each of ten single lines, once to the measured and once
to the calculated points. The calculated widths are 0.968 to 1.059 of the measured ones (28.5° to 128.4°, mean 1.015);
the sample's, at seven lines with its size terms fitted, 0.985 to 1.021. The file was fitted on this same standard, so
the first comparison shows that the file and its reading are sound; the size below is the independent check.

**The size against the round robin.** The size terms are the size profile's Lorentzian FWHM (Size L, in degrees of
2θ, times 1/cos θ) and the square of its Gaussian FWHM (Size G, times 1/cos²θ). Their integral breadths combine as
the paper's equation 18, β = β_G exp(−k²)/erfc(k) with k = β_L/(√π β_G), and the volume-weighted size is λ/β with β in
radians at cos θ = 1 and λ = 1.54056 Å. This fit gives 227 Å. The paper's Table 4 gives, for Le Mans, D_R = 224 (1) Å
with the strain set to the standard's (this project's model) and 235 (2) Å with a strain term free. The 1 % difference
is within the spread of the instruments in that table (216 Å to 227 Å for the same model). Derived from the pinned
values above by the paper's equations; nothing here is a reference value the check compares.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 29 | 27 |
| reduced χ² | 3.596 | 3.636 |
| R<sub>wp</sub> | 8.06 % | 8.11 % |

A second fit from the result changes χ² by less than 0.03 %.

U and V of the standard are fixed at 0, in the instrument file and in the sample too, because free they brought the Gaussian width to zero inside the range. `data/lemans.irf` is made anew from this fit. The standard ends at reduced χ² 4.744 and the sample at 2.528, with a size of 226 Å. The sections on the width check, on the file held against the standard and on the roughness trials describe the fits with U and V free. Two of the trials were repeated: without roughness χ² is 3.006 and the B iso are −0.239(3) and −0.313(20) Å²; fitted from 38° it is 1.965, with B iso 0.03(4) and 0.14(5) Å² and b undetermined.
