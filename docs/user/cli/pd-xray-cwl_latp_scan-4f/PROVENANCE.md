# pd-xray-cwl_latp_scan-4f — provenance

Built by `tools/cli_projects/build_catalogue_projects.py` (`catalogue_latp_fixture.py`) from the example
`pd-xray-cwl_latp-bm01_scan`.

## Sources

- **Data and model:** `pd-xray-cwl_latp-bm01_scan`'s project, its `.edi` files unchanged except the name, the
  description and the template's data, which the fixture holds, and four of its patterns, `latp_312.dat`, `latp_304.dat`, `latp_296.dat` and `latp_288.dat`, copied
  byte for byte. That project's `PROVENANCE.md` names where they come from: provided by the project owner;
  licence not recorded.

## Why these four

The template first and then every 8th pattern, so the four span the start of the scan while each fit can start from
the one before. With every 24th pattern (`latp_288`, `latp_264`, `latp_240`), `latp_240` started from `latp_264`
ended without a convergence verdict, which the checks would read as a failed run.

## Pins

From `python -m edi fit` of a copy (`OMP_NUM_THREADS=1`): 59 free parameters (a reference: the count follows from the
model), and per file the reduced χ² (relative tolerance 10⁻⁵) and the LATP cell c (10⁻⁴ Å), regression pins.

| file | reduced χ² | c (Å) | iterations |
| --- | --- | --- | --- |
| `latp_312.dat` | 1.422321·10⁸ | 20.82674 | 5 |
| `latp_304.dat` | 1.437673·10⁸ | 20.83157 | 17 |
| `latp_296.dat` | 1.476181·10⁸ | 20.83880 | 18 |
| `latp_288.dat` | 1.408974·10⁸ | 20.85007 | 18 |

The project rebuilt here replaced an earlier one made from a summed pattern of a different measurement, with
synthetic frames for negative points and an empty frame; those cases are covered by the scan fixtures under
`tests/fixtures/`.

## Pins re-taken with crysta build-3fcc7925

crysta build-3fcc7925 adds the tails of time-of-flight reflections centred just outside the measured range, and
resumes a descent whose final polish shows it had not converged. Both move this fit, so its regression pins were
re-taken from `python -m edi fit` with that build. Reference values are unchanged.

| run | quantity | before | after |
| --- | --- | --- | --- |
| default | `results[latp_296.dat].fit_result.reduced_chi_square` | 147618082.77915654 | 147601939.75607044 |
| default | `results[latp_288.dat].fit_result.reduced_chi_square` | 140897373.7295963 | 141240883.16532645 |
| default | `results[latp_288.dat].latp.cell.length_c` | 20.850068 | 20.85029308919547 |

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: results[latp_312.dat].fit_result.reduced_chi_square 142232098.7639063 →
142228766.76932976; results[latp_304.dat].fit_result.reduced_chi_square 143767296.62559643 → 143756510.3957395;
results[latp_296.dat].fit_result.reduced_chi_square 147601939.75607044 → 147598849.9391444;
results[latp_288.dat].fit_result.reduced_chi_square 141240883.16532645 → 140761031.9166891;
results[latp_288.dat].latp.cell.length_c 20.85029308919547 → 20.849933243047367.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; the default descent now
runs fast descent and the ladder for three iterations each from the start and continues with the one at the lower χ².
Measured with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`,
`OMP_NUM_THREADS=4`: results[latp_288.dat].fit_result.reduced_chi_square 140761031.9 → 140761272;
results[latp_288.dat].latp.cell.length_c 20.84993324 → 20.84994082. No `reference` value moved.

**Re-pinned 2026-11-14.** `results.csv` now writes each value rounded to its uncertainty and the reduced χ² to two
significant digits, so the χ² pins hold the row's rounded values: 142228766.8 → 140000000 (latp_312), 143756510.4 →
140000000 (latp_304), 147598849.9 → 150000000 (latp_296), 140761272.0 → 140000000 (latp_288). The cell length c pins
take the row's values: 20.826738 → 20.82669, 20.831573 → 20.83146, 20.838796 → 20.8388, 20.84994082 → 20.85006. The
latp_304 move (0.13 s.u.) is already there with crysta `2b6b981`; the latp_288 move (0.14 s.u.) is not (with
`2b6b981` it stays within the old bound) and comes from the damping changes since, the floor after a refused step and
the restart after an undamped step, which take a different path to the same minimum. Measured with `python -m edi fit --report machine` linked against crysta
`cfd36a55`, `OMP_NUM_THREADS=1`. No `reference` value moved.

**Re-pinned 2026-11-15.** `cli_projects.py` now reads each file's result at full precision from a fresh, completed
prefix of the scan, since `results.csv` keeps reporting precision, so the χ² pins hold the raw values: latp_312
142228752.2, latp_304 143756683.8, latp_296 147598919.8, latp_288 142118683.2. Measured with
`python tools/checks/cli_projects.py` linked against crysta `77f2364d`.

**Re-pinned 2026-11-15, Auto descent.** crysta's default descent is now Auto: each chained point
of a sequential fit runs fast descent alone. latp_288 settles slightly lower, χ² 141022536.2 and `length_c` 20.84994;
the other files stay within their bounds. Measured with `python tools/checks/cli_projects.py` linked against crysta
`5dcfe9f0`, whose fitting code is the same as `5747d2de`'s.
