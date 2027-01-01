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

### A bound for fits that end where they did

Thirteen cases also store their reduced chi-square and are not compared to 5e-9, a bound made for two programs that report
one fit. A fit stops once chi-square changes by less than 1e-4 relative, so a change of the path alone moves its last
digits. Twelve of them are held to `fit_bound.py`:

- **Chi-square** at most 1e-6 relative above the stored one, and at most 1e-4 below it. A lower one at the same values
  would mean that something else is fitted.
- **Each value** within 0.1 of its stored uncertainty.
- **Each uncertainty** within 1 %.

The 1e-6 and the 1 % are chosen margins, not derived ones: they lie well above what was measured on these fits and well
below what has to be refused. The 0.1 goes with the 1e-6: near the minimum a relative rise r of chi-square moves the
parameters by up to sqrt(r * (points - free)) uncertainties, 0.04 to 0.09 for the first five cases below.

| Case                                  | Chi-square, relative | Largest move, in s.u. | Largest change of an s.u. |
| ------------------------------------- | -------------------- | --------------------- | ------------------------- |
| `pd-neut-cwl_cosio-d20`               | +4.1e-8              | 0.007                 | 0.007 %                   |
| `pd-neut-cwl_cosio-d20_start-1`       | +1.6e-7              | 0.010                 | 0.022 %                   |
| `pd-neut-tof_si-sepd`                 | +1.1e-7              | 0.010                 | 0.012 %                   |
| `pd-neut-tof_si-sepd_ikeda-carpenter` | -2.8e-8              | 0.013                 | 0.013 %                   |
| `pd-neut-xray-cwl_pbso4-d1a-lab`      | -3.6e-8              | 0.028                 | 0.085 %                   |
| `pd-xray-cwl_sucrose-11bm`            | +2.6e-8              | 0.00004               | 0.00016 %                 |
| `pd-neut-tof_ncaf-wish`               | -1e-10               | 0.002                 | 0.005 %                   |

These seven keep their earlier numbers. The stored chi-square is that of an older crysta which gives the stored values
back exactly: of 18 December for the first five, of 23 December for the last two. The table compares it with the crysta
of 25 December 2026:

| Case                       | Stored chi-square | On 25 December | Iterations, before and after |
| -------------------------- | ----------------- | -------------- | ---------------------------- |
| `pd-xray-cwl_sucrose-11bm` | 1.87173913        | 1.871739179    | 5, 5                         |
| `pd-neut-tof_ncaf-wish`    | 9.496660897       | 9.496660896    | 13, 8                        |

`pd-xray-cwl_pbso4-lab`, `pd-neut-cwl_cosio-d20_2k` and
`pd-xray-cwl_ceo2-round-robin` are held to the same bound around the numbers recorded on 2026-12-25, so that the next
harmless change of the path does not turn them red.

`pd-neut-cwl_lbco-hrpt_start-4` joined them on 2027-01-01 with its numbers unchanged. It frees a B iso for La and for Ba,
which share one site, so the data give only their sum: the uncertainties are 37 and 60 where the values are 0.5. Such a
pair magnifies the rounding of each processor and compiler. Two builds gave 59.91529122 and 59.9152919 for the stored
59.91529114, 1.3e-9 and 1.27e-8 relative, at the same values and the same chi-square.

`pd-xray-cwl_pbso4-lab_pawley` was recorded again on 2026-12-27. An intensity whose peak lies beyond the measured range
is now held at the mean of the measured ones, where before it fell with every fit. Chi-square ends at 2.175013 instead
of 2.223640. The example's PROVENANCE.md compares the new cell with FullProf's.

`pd-neut-cwl_lbco-hrpt_le-bail` has no single end. It was recorded on 2026-12-25 as well: 1.410601981 before, 1.388969091
once the Le Bail intensities follow the parameter step, 1.364917028 once an intensity that no cycle can update starts
from a lower level. The stored numbers are those of 25 December. The end depends on the start:

| Start                                                    | Chi-square, 23 December | 25 December |
| -------------------------------------------------------- | ----------------------- | ----------- |
| the example                                              | 1.410602                | 1.364917    |
| the end of 23 December                                   | 1.406949                | 1.381675    |
| the values FullProf fitted                               | 1.405855                | 1.382096    |
| every value mirrored about the new end                   | 1.410794                | 1.377193    |
| half that distance                                       | 1.403715                | 1.378653    |
| a fifth of that distance                                 | 1.385645                | 1.380564    |
| the new end, its intensities started from the atom sites | 1.370937                | 1.365554    |

The last two background points end up to 7.8 and 1.4 uncertainties apart, because background and intensity can stand for
each other there; the other nine values stay within 0.72. The test therefore holds:

- **Chi-square** at most 1e-4 above the stored one, and at most 2 % below it. The seven ends lie 1.3 % apart.
- **Each of the nine values** within its uncertainty.
- **Their uncertainties** within 10 %. Between the two recorded ends they change by at most 1.9 %.

It does not hold the two background points (`open_end`). The bound refuses the end recorded before.

The two programs are compared with each other at 5e-9 for all twelve, two of them with the slow cases. `moved_fits.json`
holds six fits that did end elsewhere, five on 25 December 2026 and the Pawley fit a day later, with the numbers before
and after; the bound must refuse each of them. Made-up changes of one number at a time show that each part of the bound decides on its own.

## Scan rank and pending edits in Analysis

The transaction observer uses authored rows with distinct values, seeds and uncertainties. It
runs a standalone fit and checks that another dataset still displays its own saved row. After a
rank-deficient fit, it checks that another dataset's pending start, recorded fixed input and
template fallback carry no rank advice from that fit. The observer also checks immediate and
settled pending edits, including Redo and a shared start across two points.
