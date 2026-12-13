# pd-neut-tof_ceo2-pearl_polynomial — provenance

**Built, not copied**, by `tools/cli_projects/build_c13_t6_projects.py` from the vendored FullProf fitting reference `knowledge/fitting/fullprof/pd-neut-tof_ceo2-pearl_polynomial/` (its own `PROVENANCE.md` names every file's sha256). The project is that `.pcr`'s model: its data file, excluded regions, profile, calibration, absorption, structure and background, every value at FullProf's converged state, and FullProf's free set (every parameter with a non-zero code is free). `expected.json` is written by the same script with `--expected <record-dir>` from a `python -m edi fit --report machine --verbosity full` record.

## Translations

- **Occupancy.** A `.pcr` `Occ` is site occupancy x site multiplicity / general multiplicity; the project
  declares the site occupancy.
- **`Wdt`** is `_peak_profile.cutoff_widths`.
- **Scattering lengths.** Sears (1992), `sears1992`: FullProf's own table.
- **Background.** FullProf `Nba 0` is `_background.type polynomial` with `_background.origin` = `Bkpos` = 7000 µs and
  the six coefficients as `_background.order` 0..5.

## The chi-square

The data are the XYDATA conversion of FullProf's `Ceo2_PEARL.ralf` that made, and this project pins statistics
only from it. FullProf's RALF reader (`Ins = 12`) weights the original file with sigmas 100 times too large for
the intensities it normalises, so a fit of the RALF file printed Rexp 268.76 % and chi2 4.7e-4 — a statistic of
the reader, not of the fit. The converted file (`Ins = 10`) carries X = RALF TOF / 32, Y = the intensity
FullProf read, and sigma = RALF sigma x Y / I, so its own sigmas are consistent with its intensities: FullProf's
fit of it prints Rp 4.43, Rwp 5.29, **Rexp 2.69**, **chi2 3.88**. The reference's `PROVENANCE.md` records the
conversion and its one non-FullProf value (the last point, outside the fitted range).

## Check run

`python -m edi fit <copy> --dry --report machine --verbosity full`:
`status=done`, `n_free=19`, `n_points_fitted=2237`, `iterations=1`, `reduced_chi_square=3.877572872`,
`rwp=0.05293503604`, about 0.5 s. FullProf: chi2 3.88, Rwp 5.29 %. Every referenced
parameter is within 0.27 of FullProf's standard uncertainty, and every background coefficient within 1.19.

## expected.json

| quantity | kind | source |
| --- | --- | --- |
| `n_free` | reference | the `.sum`'s number of fitted parameters, 19 |
| `param.<name>.value`, `param.background[<m>].value` | reference, tolerance 4 sigma | `Ceo2_PEARL.sum`, FullProf's refined values and standard uncertainties |
| `iterations`, `reduced_chi_square`, `rwp` | regression pin | the check run above |

## Pins re-taken with crysta build-3fcc7925

crysta build-3fcc7925 adds the tails of time-of-flight reflections centred just outside the measured range, and
resumes a descent whose final polish shows it had not converged. Both move this fit, so its regression pins were
re-taken from `python -m edi fit` with that build. Reference values are unchanged.

| run | quantity | before | after |
| --- | --- | --- | --- |
| default | `reduced_chi_square` | 3.877572872 | 3.877256659 |
| default | `rwp` | 0.05293503604 | 0.05293287759 |

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: iterations 1 → 2; reduced_chi_square 3.877256659 → 3.8772553; rwp
0.05293287759 → 0.05293286831.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; the default descent now
runs fast descent and the ladder for three iterations each from the start and continues with the one at the lower χ².
Measured with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`,
`OMP_NUM_THREADS=4`: iterations 2 → 1. No `reference` value moved.
