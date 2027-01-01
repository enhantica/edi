# pd-neut-tof_cecoal-polaris — provenance

CeCoAl₄ on POLARIS (ISIS), one time-of-flight bank, Jorgensen–Von Dreele profile, cylinder absorption, a 24-term
Chebyshev background. The example catalogue's CeCoAl₄ case, started the way a user's own measurement would be.

## Sources

- **Data and model:** `pd-neut-tof_cecoal-polaris_chebyshev`, built from FullProf's own example (the fitting project
  `knowledge/fitting/fullprof/pd-neut-tof_cecoal-polaris_chebyshev/`). The points are read from its `_data` loop by
  `tools/cli_projects/catalogue_tof_cases.py`; no fitted value is copied. The data are a POLARIS (ISIS) measurement from FullProf's
  examples; licence not recorded. Pmma, bank 2θ 145°, DIFC 6176.03076 fixed,
  cut-off 4.2 FWHM, the same excluded regions and Chebyshev domain (3001.5891 to 19004.6582 µs).

## The start

| parameter | start | why |
| --- | --- | --- |
| zero | 0, free | the zero-shift rule |
| DIFA | −1.92194, free | the calibration value the source declares |
| σ₁, γ₁ | 40, 5, free | one significant figure of the source's values |
| α₁, β₀, β₁ | 0.2971, 0.043085, 0.002867, fixed | the instrument's resolution, fixed in the source |
| ABSCOR1 | 0, free | no absorption until fitted |
| cell | 7.65, 4.05, 6.91 Å, free | the source's cell to two decimals |
| Ce z, Co z, Al2 z, Al3 x and z | 0.38, 0.81, 0.04, 0.07, 0.70, free | the source's positions to two decimals |
| Al3 occupancy | 1, free | as the source |
| Biso | 0.5 on every site, free | the displacement rule |
| scale | 20000, free | one significant figure |
| background | constant term at the 10th percentile of the fitted counts, orders 1 to 11 at 0, all twelve free; orders 12 to 23 fixed at 0 | the background rule on the source's free terms |

32 parameters are free: the source project's free set.

## Check run

`python -m edi fit <copy> --dry --report machine`: converged in 5 iterations, `n_free=32`, `n_points_fitted=3692`,
reduced χ² 2.8695, Rwp 2.088 %, under a second. That is the source project's minimum (reduced χ² 2.8695, Rwp
2.088 %); FullProf's least-squares fit of the same model prints χ² 2.85 and Rwp 2.08.

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: iterations 5 → 6.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; the default descent now
runs fast descent and the ladder for three iterations each from the start and continues with the one at the lower χ².
Measured with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`,
`OMP_NUM_THREADS=4`: iterations 6 → 2. No `reference` value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 32 | 31 |
| reduced χ² | 2.853 | 2.858 |
| R<sub>wp</sub> | 2.08 % | 2.08 % |

A second fit from the result changes χ² by less than 0.03 %.

The occupancy of Al3 is fixed at 1; free, it ended at 1.020(8). The name is CeCoAl₄, the composition of the cell (Moze et al., 1997); it was CeCoAl₃ until this date.

### A value of FullProf for the former model

`expected.json` keeps this value of FullProf under `references`, with its limit. It is compared with a fit of the
former example, kept unchanged in `tests/fixtures/projects/pd-neut-tof_cecoal-polaris`. It belongs to the former
model, with the occupancy of Al3 free.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| Al3, occupancy | 1.019771 | 0.0074 | 1.019908 | fixed |

From the former start the present model ends at the same reduced χ² (2.858), so the model makes the difference, not
the start.
