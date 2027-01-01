# sc-neut-tof_taurine-senju — provenance

Fit the amino-sulfonic acid taurine to six time-of-flight neutron single-crystal datasets from SENJU at J-PARC together, each reflection measured at its own wavelength.

## Sources

- **Model:** diffraction-lib (develop `cb2cda7be6117199be8f8cac0a666a7bccd32d90`)'s verification page `sc-neut-tof_taurine_basic` (FullProf `taurine.pcr`): the P2₁/c structure and its 14 sites.
- **Data:** `data/taurine-senju.int`, FullProf's reflection file of the taurine project with its six SENJU datasets (the dataset in column 6), one experiment each. The project embeds the 1540 reflections with a positive su (286, 255, 276, 221, 242 and 260) unchanged (h, k, l, F², su, wavelength). Its sha256 is `3a4921c04418d3112c36039bff79c10bda771be49dec163258f083c94cd8162b`.

## Start

Built by `tools/cli_projects/build_sc_projects.py`: FullProf's positions with S1 x, O1 y, N1 z and C1 x moved by 0.005 (S1 x 0.20800 for 0.20300, O1 y 0.23701 for 0.24201, N1 z 0.33658 for 0.33158, C1 x 0.33574 for 0.34074), every beta tensor 0, its scales Sc1-Sc6 and its extinction model 4 (anisotropic Larson) with x11, x22 and x33 0, x12, x13 and x23 0 and fixed. Experiments 2-6 share experiment 1's three extinction terms (one value for all). Free: every position and beta, the six scales and the three extinction terms (135 parameters). As FullProf (Rmub 3.0), the fit uses only reflections with F² > 3 su(F²).

## Differences from the source

- FullProf leaves the reflections it marks forbidden out; they have no su here and are not in the project.
- FullProf multiplies each s.u. by its parameter's codeword coefficient (its manual, eq. 3.7), and this .pcr codes the six scales and the three extinction terms with 0.20, so FullProf prints their s.u. at a fifth: x11 0.000760 against edi's 0.0036. With the 0.20 undone the s.u. agree: edi's are 1.00 to 1.02 times FullProf's for the scales, 0.94 to 0.96 for the extinction, 1.04 to 1.10 for the positions and 1.02 to 1.08 for the betas.
- FullProf prints χ² 30.1; its own reflection list gives sum((F²obs - F²calc)/su)² = 24676 over the 947 reflections, which is 30.39 over N - P = 812 as edi and FullProf's manual (eq. 3.8) define it. Started from FullProf's values, edi finds 30.41 there and goes on in 4 iterations to 30.27, the minimum it reaches from this example's start: FullProf applies its scale and extinction shifts at 0.20 too (the same codewords) and stops just above the minimum.

## Result from this start (local diagnostic)

From this start edi converges in 8 iterations to reduced χ² 30.27, wR(F²) 12.2 %, over the same 947 reflections FullProf fits (FullProf 8.40 from the same start, converged in 40 cycles: χ² 30.1, RF2w 12.2 %). Every one of the 135 parameters is within 0.6 of edi's s.u. of FullProf's value (positions within 0.41, betas 0.38, scales 0.58, extinction 0.46): x11 0.0584(36), x22 0.0139(15) and x33 0.0076(15) against FullProf's 0.0567, 0.0135 and 0.0071, and scales 2.80(6), 3.87(9), 3.25(6), 2.84(7), 2.78(6) and 2.97(6) against FullProf's 2.78, 3.85, 3.23, 2.83, 2.74 and 2.96.

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: iterations 8 → 7; reduced_chi_square 30.27111635 →
30.27112019.

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 7 → 5; reduced_chi_square 30.27112019 → 30.27111635.
No `reference` value moved.

## Experiment and banks

The SENJU experiment is stored in `project/experiments/senju.edi`. Its bank blocks are
`senju_1`, `senju_2`, `senju_3`, `senju_4`, `senju_5`, `senju_6`. Their block IDs still identify the bank-specific settings
and parameters in the analysis and fit results.

**Descent named 2026-12-12.** Fast descent became the default descent, and the project names `_minimizer.descent auto`,
since 2026-12-24 called `combined`, to fit as before. The numbers given here for that choice (reduced chi-square 163.06
for fast descent, 138.73 for the two-trial descent) were wrong: they came from `crysta fit` on crysta `47566c4b`, which
fitted the three shared extinction terms of each experiment on their own (150 free parameters in place of 135).

**Measured again 2026-12-24.** With `crysta fit --dry --verbosity full` on crysta `d97908ca4`, which keeps the shared
terms equal, `OMP_NUM_THREADS=4`, from this start (135 free parameters, 947 reflections):

| Descent | Iterations | Reduced chi-square |
| --- | --- | --- |
| `combined`, as the project names it | 4, after 3 trial iterations of each of the two others | 30.27112013 |
| `fast_descent`, the default | 7 | 30.27112013 |
| `ladder` | 7 | 30.27112018 |

All three reach the same minimum, the one described above.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 135 | 135 |
| reduced χ² | 30.27 | 30.27 |
| R<sub>wp</sub> | 12.19 % | 12.19 % |

A second fit from the result changes χ² by less than 0.03 %.
