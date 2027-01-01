# pd-neut-tof_si-sepd — provenance

Silicon on SEPD (Argonne), one time-of-flight bank, Jorgensen–Von Dreele profile. The example catalogue's Si SEPD case,
started the way a user's own measurement would be.

## Sources

- **Data:** the measured points of `pd-neut-tof_si-sepd_start-2` (diffraction-lib's dataset `meas-si-sepd`), read
  from that project's `_data` loop by `tools/cli_projects/catalogue_tof_cases.py`. No fitted value is copied. They are
  the 5600 points of `data/measured/si-sepd.xye` in `easyscience/diffraction` at commit `3ec801667904578ea39f1a4f4aa941866543a669` (sha256
  `b798ebf3ad0b845e27d3f3ff95a5497899e60b7bee7d21771d06925a98127eab`), licence BSD-3-Clause.
- **Model:** diffraction-lib's Si SEPD tutorial (`docs/docs/tutorials/` at develop `cb2cda7b`) and the same edi
  project: Fd-3m (origin choice 2), Si on 8a, bank 2θ 144.845°, DIFC 7476.91 and DIFA −1.54 µs/Å² fixed, α₁ fixed
  (0.5971 there), cut-off 8.2 FWHM.

## The start

| parameter | start | why |
| --- | --- | --- |
| d-to-TOF zero | 0, free | the catalogue's zero-shift rule |
| σ₀, σ₁, γ₁, β₀, β₁ | 3, 30, 3, 0.04, 0.01, free | one significant figure of the tutorial's values |
| α₁ | 0.5, fixed | rounded; the source has 0.5971 |
| cell a | 5.43, free | two decimals |
| Si Biso | 0, free | visibly below the result |
| scale | 350, free | visibly away from the result |
| background | 14 points, flat at 120, free | the source's points |

23 parameters are free: the source project's free set.

## Left out

diffraction-lib estimates the background automatically and fits in four stages with the `bumps (lm)` minimizer; this
project fits everything at once with edi's own minimizer.

## Check run

From the earlier start, `python -m edi fit <copy> --dry --report machine` converged in 10 iterations, `n_free=23`, `n_points_fitted=5600`,
reduced χ² 3.6111, Rwp 6.941 %, under a second. That is the minimum `pd-neut-tof_si-sepd_start-2` and `start-5`
reach (reduced χ² 3.6111, Rwp 6.941 %).

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: iterations 10 → 9.

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 9 → 7. No `reference` value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 23 | 23 |
| reduced χ² | 3.611 | 3.614 |
| R<sub>wp</sub> | 6.94 % | 6.94 % |

A second fit from the result changes χ² by less than 0.03 %.

The fixed α₁ makes the difference: it is now 0.5, and with 0.5971, as in the reference, the new start gives a = 5.430882 Å.

### A value of FullProf for the former model

`expected.json` keeps this value of FullProf under `references`, with its limit. It is compared with a fit of the
former example, kept unchanged in `tests/fixtures/projects/pd-neut-tof_si-sepd`. It belongs to the former model, with
α₁ fixed at 0.5971.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| cell a | 5.430883 | 0.00012 | 5.430882 | 5.4311 |

From the former start the present model ends at the same reduced χ² (3.614), so the model makes the difference, not
the start.
