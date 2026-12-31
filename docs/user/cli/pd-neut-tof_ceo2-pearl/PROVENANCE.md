# pd-neut-tof_ceo2-pearl — provenance

CeO₂ (NBS SRM 674a) on PEARL (ISIS), one time-of-flight bank, Jorgensen–Von Dreele profile, cylinder absorption, a
six-term polynomial background. A calibration: the standard's cell is fixed and the bank's zero, DIFC and DIFA are
fitted. The example catalogue's CeO₂ case, started the way a user's own measurement would be.

## Sources

- **Data and model:** `pd-neut-tof_ceo2-pearl_polynomial`, built from FullProf's own example (the fitting project
  `knowledge/fitting/fullprof/pd-neut-tof_ceo2-pearl_polynomial/`). The points are read from its `_data` loop by
  `tools/cli_projects/catalogue_tof_cases.py`; no fitted value is copied. The data are a PEARL (ISIS) measurement from FullProf's
  examples; licence not recorded. Fm-3m, cell 5.410495 Å fixed, bank 2θ 90°,
  cut-off 8 FWHM, the same excluded regions, polynomial origin 7000 µs.

## The start

| parameter | start | why |
| --- | --- | --- |
| zero | 0, free | the zero-shift rule |
| DIFC | 4680, free | a nominal value: the source declares none apart from its fitted 4677.93, so three significant figures of it |
| DIFA | 1.7621, free | the calibration value the source declares |
| α₁, β₀, β₁, σ₁, σ₂, γ₁ | 0.3, 0.03, 0.03, 80, 4, 5, free | one significant figure of the source's values |
| ABSCOR1 | 0, free | no absorption until fitted |
| Biso | 0.5 on both sites, free | the displacement rule |
| scale | 2000, free | one significant figure |
| background | constant term at the 10th percentile of the fitted counts, orders 1 to 5 at 0, all free | the background rule |

19 parameters are free: the source project's free set.

## Check run

`python -m edi fit <copy> --dry --report machine`: converged in 5 iterations, `n_free=19`, `n_points_fitted=2237`,
reduced χ² 3.8776, Rwp 5.294 %, under a second, with DIFC 4677.88. That is the source project's minimum (reduced χ²
3.8776, Rwp 5.294 %); FullProf's fit of the same model prints χ² 3.88 and Rwp 5.29.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; the default descent now
runs fast descent and the ladder for three iterations each from the start and continues with the one at the lower χ².
Measured with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`,
`OMP_NUM_THREADS=4`: iterations 5 → 2. No `reference` value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 19 | 18 |
| reduced χ² | 3.877 | 3.876 |
| R<sub>wp</sub> | 5.29 % | 5.29 % |

A second fit from the result changes χ² by less than 0.03 %.
