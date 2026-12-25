# Analytic rank witnesses

The references here are linear algebra, independent of the fit implementation.
The existing polynomial-background fixture supplies measured observations with
unit errors and zero phase scale. Its coordinate is `u = (x - 40) / 40`.

| Case           | Design columns                                                 | Analytic null space              | Dropped directions              |
| -------------- | -------------------------------------------------------------- | -------------------------------- | ------------------------------- |
| exact          | `1, u`, with `u = 1`                                           | span of `(1, -1)`                | 1                               |
| near           | `1, u`, with `u = 1 + epsilon*t`                               | Numerically near the exact case  | Input to the implementation ADR |
| partial        | `1, u, u²`, with four observations at each of `u = -1/2, +1/2` | span of `(1, 0, -4)`             | 1                               |
| two_directions | `1, u, u²`, with `u = 1`                                       | span of `(1, -1, 0), (1, 0, -1)` | 2                               |

For the near case, `t = -4, ..., 4`, so `sum(t) = 0` and
`sum(t²) = 60`. Thus `JᵀJ = [[9, 9], [9, 9 + 60 epsilon²]]`,
and `kappa(J) ~ 2 sqrt(9/60) / epsilon`. The chosen `epsilon = 1e-9`
therefore gives `kappa(J) ~ 7.746e8`. These numbers come from this design,
not from any solver cutoff.

The rank cutoff and column-participation threshold are implementation ADR inputs.
Neither is discovered by inspecting production code.

For the determined control, `u = t/8` and
`y = 5 + 2u + [1, -2, 1, 0, 0, 0, 1, -2, 1]`.
The residual is orthogonal to both columns, its sum of squares is 12, and
`JᵀJ = diag(9, 60/64)`. With two free parameters and nine observations,
the closed-form covariance is `(12/7) (JᵀJ)⁻¹`.

In the partial case the residual is `[1, -1, -1, 1, 1, -1, -1, 1]`,
orthogonal to the constant and odd columns. The odd coefficient is identifiable
at its declared value of 2; only the constant and quadratic coefficients load
on the null direction.

## Catalogue regression pins

`catalogue_regression.json` is a regression reference, not a diffraction-accuracy
oracle. `capture_catalogue.py` records the complete committed example recipes
from edi `63a28d29b77d23d4704a4ec51424427e6ce009df` against SDK
`3f789efdac8f387097a312fd58c42d870d5645a0`. That SDK tree equals the
engine dev tree `c390352bd` before the rank-diagnostic change.

The generator checks the installed and linked SDK identities and rejects changed
product/example files. Every input byte is hashed. Each registered catalogue case
has separate native-engine and consumer pins: their existing parameter selections
can differ, as in the Taurine example. No recipe is altered to obtain a match.

The comparison bounds, relative `5e-9` and absolute `5e-10`, come from the
existing machine-record parity contract in `tests/fixtures/e05_t1/README.md`.
Determined-fit admission uses the frozen capture, never the candidate's new flags.

The cases below were recorded again with crysta `dd5f893c6e286f1a33650729fd3ffcbacb2c5b9e`; both programs give
the same numbers. The other cases keep the original capture.

| Case                                  | Reduced chi-square before | After       | Reason                                                                           |
| ------------------------------------- | ------------------------- | ----------- | -------------------------------------------------------------------------------- |
| `pd-neut-cwl_cosio-d20_2k`            | 6.689428673               | 6.685732224 | A trial with a negative Lorentzian peak width is rejected                        |
| `pd-xray-cwl_ceo2-round-robin_sample` | 8.478740431               | 2.538481766 | The example frees its surface roughness and B iso (15 free parameters, was 11)   |
| `pd-xray-cwl_ceo2-round-robin`        | 4.766674895               | 4.695243532 | The 444 reflection at 161°, beyond the data, no longer limits the Gaussian width |

Four cases were recorded once more on 2026-12-25; both programs give the same numbers.

| Case                                | Reduced chi-square before | After       | Reason                                                                                                                     |
| ----------------------------------- | ------------------------- | ----------- | -------------------------------------------------------------------------------------------------------------------------- |
| `pd-xray-cwl_ceo2-round-robin`      | 4.695243532               | 4.653854262 | A step that would leave the limits of the model now follows them (4.690886 without that)                                  |
| `pd-xray-cwl_pbso4-lab`             | 2.975780656               | 2.975771822 | The same change                                                                                                            |
| `pd-neut-cwl_cosio-d20_2k`          | 6.685732224               | 6.686314492 | The same change; accepted although it ends higher, see below                                                               |
| `sc-neut-tof_taurine-senju`, engine | 138.7293989               | 30.27112013 | The extinction coefficients shared by the detector banks are one free value, as in edi; 135 free parameters instead of 150 |

A case is recorded again only when its fit ends no higher than before. `pd-neut-cwl_cosio-d20_2k` is the one accepted
exception: it ends 8.7e-5 higher, relative, which is less than the 1e-4 at which a fit stops, after 7 iterations instead
of 12, and no parameter moves by more than 0.2 of its uncertainty.

The test gives both programs the CeO2 standard as it was before the sample joined it. For `pd-xray-cwl_pbso4-lab` and
`sc-neut-tof_taurine-senju` the hash of `analysis/analysis.edi` is new as well: its line `_minimizer.descent auto` now
reads `_minimizer.descent combined`, the new name of the same option.

## Scan rank and pending edits in Analysis

The transaction observer uses authored rows with distinct values, seeds and uncertainties. It
runs a standalone fit and checks that another dataset still displays its own saved row. After a
rank-deficient fit, it checks that another dataset's pending start, recorded fixed input and
template fallback carry no rank advice from that fit. The observer also checks immediate and
settled pending edits, including Redo and a shared start across two points.
