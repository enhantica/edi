# threshold breach list — edi (quiet-box re-measured baseline)

Re-measured 2026-08-26 (refreshed post-move at `5047dd84` after the unit-tier disposition moves).
Python tiers: `pixi run per-pr-measure` (serial), start 1-minute load 1.71 against
`QUIET_THRESHOLD_LOAD_1M = 2.0`; in-run load samples (max 16.5) are the measured suite's own
unpinned-OMP threads (its crysta-consumer fits), not contention. C++ tier: one solo timed Release
run per case (process wall clock) at `e20b4012`, start load 1.76, max sample 1.76 — the three
previously declared `UNMEASURED` holes are closed at 0.006–0.009 s (startup floor 0.005 s) and
now survive regeneration (the foreign-value carry fix in tools/checks/per_pr_runtimes.py), so the
`unit/cpp` tier is measured with zero breaches and zero holes.

Added 42 native unit cases measured solo on 2026-09-01 with
`build/tests/core/edi_tests --duration=true --no-skip=true`. The initial combined shapes exposed
two bound breaches (0.110 s and 0.169 s); splitting the independent assertions, without dropping
any, reduced the slowest new row to 0.096 s. All 45 native rows are now banked.

⛔ Every bound is UNCHANGED. edi declares no fitting corpus, so the `fitting` bound does not
apply. This list replaces the 2026-08-25 baseline under the do-not-inherit rule; near-bound
members flip run-to-run at ±10 ms (three of the four new rows sit exactly at 0.100–0.120 s), and
the dispositions for the input list live in
`tests/threshold-dispositions.json`.

**Zero rows (2026-08-26, post step-5):** every tier meets its ruled bound with no exceptions.
The last row (the `c06_t2` fixture-cost guard) resolved WITH the step-5 marker retirement as a
ruling-39 deletion-with-a-note — its subject (the marker-based exclusion a module cost could
escape) no longer exists; the note naming the lost claim and the surviving coverage lives in
`tests/threshold-dispositions.json`.

**Two temporary rows (2026-10-01, edi PR #93):** the two five-bank NCAF WISH projects run their
pinned fit in the `system` tier and breach its 5 s bound. Owner decision (development hub
`knowledge/decision-records.md`, "edi PR #93's two five-bank fits land as temporary threshold
breaches until ") lands them as listed breaches, with the projects kept `executing: true`.
Cause:, the crysta engine running about 4x slower inside edi than on its own; the fix (edi
`b5f8352`, crysta `ce21eba6`/`a4d5c2cd`) is on the `-structure-categories` branches.
Removal condition: re-measure both nodes once merges into edi main, and drop each row whose test
then meets the 5 s bound. The runtimes were measured serially by
`pixi run per-pr-measure` from a start 1-minute load of 3.33, above the 2.0 quiet bound.

| tier | measured n | bound | breaches | % | max | unmeasured |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `unit/py` | 117 | 0.1 s | **0** | — | 1.170 s | 0 |
| `unit/cpp` | 45 | 0.1 s | **1** | — | 0.341 s | 0 |
| `integration` | 103 | 1.0 s | **163** | — | 21.630 s | 0 |
| `system` | 77 | 5.0 s | **92** | — | 174.230 s | 0 |
| **total** | **342** | | **256** | | | **0** |

Measured-count columns retain the dated corpus above; listed breach counts include
the exact-archive exception below.

## Breaches, per tier, slowest first

### `unit/py` — bound 0.1 s, 0 breach(es)

- none

### `unit/cpp` — bound 0.1 s, 0 breach(es)

- none

### `integration` — bound 1.0 s, 2 breach(es)

- 21.630 s — `tests/integration/app/test_online_copy_choice.py::test_linked_scan_read_ahead_and_priority[213-progress]`
  - Focused Linux Qt replay with pytest `--durations=0`. The case opens the production
    app and fits two verified members over the held transport.

- 1.518 s — `tests/integration/py/test_e04_t5_calculator_save.py::test_e04_t5_writer_emits_calculator_on_each_experiment`
  - Recorded in `tests/per-pr-runtimes.tsv`.

### `system` — bound 5.0 s, 6 breach(es)

- 72.180 s — `tests/system/py/test_c34_t24_cli_variants.py::test_every_executing_project_runs_every_pinned_variant_from_project_data[pd-neut-tof_ncaf-wish-5bank_start-5-0]`
  - cause:, crysta about 4x slower inside edi (fix: edi `b5f8352`, crysta
    `ce21eba6`/`a4d5c2cd`, on `-structure-categories`). Remove when, re-measured after
    Merges into edi main, it meets the 5 s bound.
- 48.760 s — `tests/system/py/test_c34_t24_cli_variants.py::test_every_executing_project_runs_every_pinned_variant_from_project_data[pd-neut-tof_ncaf-wish-5bank_start-fullprof-0]`
  - cause:, crysta about 4x slower inside edi (fix: edi `b5f8352`, crysta
    `ce21eba6`/`a4d5c2cd`, on `-structure-categories`). Remove when, re-measured after
    Merges into edi main, it meets the 5 s bound.
- 110.450 s — `tests/system/py/test_c34_t24_cli_variants.py::test_every_executing_project_runs_every_pinned_variant_from_project_data[pd-neut-tof_ncaf-wish-5bank_scan-6p-0]`
  - cause:, the six-point five-bank series example fits six joint five-bank points, and one
    five-bank point alone takes longer than the bound (2026-11-16 decision, development hub
    `knowledge/decision-records.md`). Remove when, re-measured after the next five-bank engine
    speed-up merges into edi main, it meets the 5 s bound.

- 42.160 s — `tests/system/py/test_project_file_text_contract.py::test_real_text_tab_actor[ProjectText::test_exact_classic_archive_opens_and_saves]`
  - Tracked issue: "Saving a 65,535-member classic ZIP is slow" (2026-11-01).
    CI: 42.160 s (the committed runtime bank); local: 16.440 s (the unchanged
    real-app actor using tmpfs). Keep its open/save/reopen and both exact-count
    assertions. Remove this entry after the native save is fixed and the same
    full actor is measured below the unchanged 5 s system bound.

- 41.470 s — `tests/system/py/test_c34_t24_cli_variants.py::test_every_executing_project_runs_every_pinned_variant_from_project_data[pd-neut-cwl_nio-d20_synthetic-0]`
  - Temporary exception `de7388f85`. The pinned CLI test runs the complete synthetic
    Type IV NiO fit and verifies its result. Two serial measurements took 41.470 s
    and 42.880 s with the pinned SDK. Remove this exception when the complete fit
    meets the unchanged 5 s system bound or the test moves to the slow tier.

- 17.430 s — `tests/system/py/test_assistant_fit_sequence.py::test_joint_powder_matches_fullprof_for_the_shared_factors`
  - The standard sequence fits both complete powder patterns with the shared FullProf free
    population. The runtime was measured serially with four OpenMP threads.
    Remove this entry after the full fit, with the same independent FullProf
    agreement and both banks, is re-measured below the 5 s system bound.

## Breaches added 2026-12-19, banking dev's missing rows

These rows arrived with tests merged from dev before their runtimes were banked. Each is listed so
the runtime record can be refreshed; the fix is in the test (the tests lane), and an entry is
removed when its test is re-measured below the bound. Group by file, slowest first.

### `tests/integration/py/test_cif_import_contract.py` — 116 breach(es), integration tier

A weekly-only file: each case reads one CIF item variant through the real import and save. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 3.700 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.rise_time_epithermal_1:_edi_instrument_profile.rise_time_epithermal_1:s0:v0-item-structure-project]`
- 3.520 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[refln.strain:_edi_refln.strain:s0:v1-column-experiment-collection-path]`
- 3.350 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a1:_edi_instrument_profile.asym_bb_a1:s0:v2-item-experiment-factory-str]`
- 3.340 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[refln.size_larea:_edi_refln.size_larea:s1:v0-item-experiment-collection-str]`
- 3.320 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[_instrument_correction.*:_instrument_correction.*:s0:v3-item-experiment-collection-str]`
- 3.260 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.size_tau:_edi_microstructure_shape.size_tau:s0:v1-column-experiment-project]`
- 3.060 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.decay_beta:_edi_instrument_profile_table.decay_beta:s0:v3-column-structure-project]`
- 3.010 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_fcj_dl:_edi_instrument_profile.asym_fcj_dl:s0:v2-item-structure-collection-path]`
- 2.990 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.crystallite_larea_2:_edi_microstructure_shape.crystallite_larea_2:s1:v3-column-structure-factory-str]`
- 2.850 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument.calib_d_to_tof_thermal_offset:_edi_instrument.calib_d_to_tof_thermal_offset:s1:v0-column-structure-project]`
- 2.780 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_lorentz_gamma_2:_edi_peak_correction.broad_lorentz_gamma_2:s0:v2-item-experiment-collection-str]`
- 2.770 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.decay_beta:_edi_instrument_profile_table.decay_beta:s0:v3-column-structure-collection-str]`
- 2.680 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_fcj_dl:_edi_instrument_profile.asym_fcj_dl:s0:v4-column-structure-factory-path]`
- 2.590 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.angle_2:_edi_microstructure_shape.angle_2:s1:v3-item-structure-collection-path]`
- 2.520 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a1:_edi_instrument_profile.asym_bb_a1:s1:v0-item-structure-factory-str]`
- 2.490 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_gauss_fwhm:_edi_instrument_profile_table.broad_gauss_fwhm:s0:v0-column-structure-factory-str]`
- 2.470 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.broad_gauss_w:_edi_instrument_profile.broad_gauss_w:s1:v2-item-structure-collection-edi-path]`
- 2.270 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.centre_shift:_edi_instrument_profile_table.centre_shift:s0:v4-column-structure-collection-path]`
- 2.150 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a0:_edi_instrument_profile.asym_bb_a0:s1:v4-item-structure-collection-edi-path]`
- 2.110 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_gauss_fwhm:_edi_instrument_profile_table.broad_gauss_fwhm:s0:v0-item-structure-factory-path]`
- 2.080 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_lorentz_gamma_2:_edi_peak_correction.broad_lorentz_gamma_2:s1:v1-item-experiment-factory-str]`
- 2.050 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.broad_gauss_u:_edi_instrument_profile.broad_gauss_u:s1:v4-column-structure-factory-str]`
- 2.040 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[_peak_correction.*:_peak_correction.*:s0:v4-item-experiment-collection-edi-path]`
- 2.040 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_fcj_dl:_edi_instrument_profile.asym_fcj_dl:s0:v3-item-structure-project]`
- 2.040 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[linked_structure.magnetic_d_min_mode:_edi_linked_structure.magnetic_d_min_mode:s0:v4-column-structure-factory-path]`
- 2.030 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.decay_beta:_edi_instrument_profile_table.decay_beta:s0:v2-item-experiment-collection-path]`
- 1.980 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a0:_edi_instrument_profile.asym_bb_a0:s1:v3-column-structure-project]`
- 1.970 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_lorentz_x:_edi_peak_correction.broad_lorentz_x:s1:v4-column-structure-collection-path]`
- 1.960 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_correction.calib_d_to_tof_thermal_offset:_edi_instrument_correction.calib_d_to_tof_thermal_offset:s0:v1-item-structure-collection-path]`
- 1.920 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[_peak_correction.*:_peak_correction.*:s0:v4-item-structure-factory-str]`
- 1.920 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a1:_edi_instrument_profile.asym_bb_a1:s0:v2-item-experiment-factory-path]`
- 1.900 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_profile.mixing_eta_0:_edi_peak_profile.mixing_eta_0:s0:v2-item-structure-collection-str]`
- 1.880 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.rise_alpha:_edi_instrument_profile_table.rise_alpha:s1:v1-column-experiment-factory-str]`
- 1.860 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.rise_alpha:_edi_instrument_profile_table.rise_alpha:s1:v1-column-structure-factory-path]`
- 1.850 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.rise_time_epithermal_1:_edi_instrument_profile.rise_time_epithermal_1:s0:v1-item-structure-project]`
- 1.830 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.rise_time_thermal_1:_edi_instrument_profile.rise_time_thermal_1:s1:v1-column-structure-collection-path]`
- 1.830 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.crystallite_lvol_2:_edi_microstructure_shape.crystallite_lvol_2:s1:v1-column-structure-project]`
- 1.820 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_epithermal_0:_edi_instrument_profile.decay_time_epithermal_0:s1:v4-column-structure-collection-path]`
- 1.780 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a1:_edi_instrument_profile.asym_bb_a1:s0:v3-item-structure-collection-edi-path]`
- 1.770 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[linked_structure.magnetic_d_min_mode:_edi_linked_structure.magnetic_d_min_mode:s0:v4-item-structure-factory-path]`
- 1.760 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.angle_2:_edi_microstructure_shape.angle_2:s1:v2-item-structure-factory-path]`
- 1.730 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.decay_time_thermal_0:_edi_peak_correction.decay_time_thermal_0:s1:v2-column-structure-collection-str]`
- 1.720 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_thermal_1:_edi_instrument_profile.decay_time_thermal_1:s0:v4-item-structure-collection-path]`
- 1.700 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_epithermal_1:_edi_instrument_profile.decay_time_epithermal_1:s1:v2-item-structure-project]`
- 1.700 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[refln.size_lvol:_edi_refln.size_lvol:s1:v2-item-structure-factory-path]`
- 1.690 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s1:v4-column-structure-collection-path]`
- 1.680 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_thermal_1:_edi_instrument_profile.decay_time_thermal_1:s0:v3-column-structure-collection-str]`
- 1.670 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s1:v4-item-experiment-factory-path]`
- 1.660 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_lorentz_gamma_0:_edi_peak_correction.broad_lorentz_gamma_0:s1:v2-item-experiment-factory-path]`
- 1.650 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure.size_axial_form:_edi_microstructure.size_axial_form:s0:v2-item-structure-project]`
- 1.620 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_thermal_1:_edi_instrument_profile.decay_time_thermal_1:s0:v2-column-structure-factory-str]`
- 1.560 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_lorentz_fwhm:_edi_instrument_profile_table.broad_lorentz_fwhm:s0:v0-item-structure-collection-path]`
- 1.550 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_limit:_edi_instrument_profile.asym_bb_limit:s0:v3-item-structure-project]`
- 1.550 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.size_tau:_edi_microstructure_shape.size_tau:s0:v1-item-structure-collection-path]`
- 1.540 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_profile.mixing_eta_0:_edi_peak_profile.mixing_eta_0:s0:v1-item-structure-collection-edi-path]`
- 1.530 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.crystallite_lvol_2:_edi_microstructure_shape.crystallite_lvol_2:s1:v1-column-structure-factory-str]`
- 1.520 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.length_3:_edi_microstructure_shape.length_3:s1:v2-column-structure-project]`
- 1.520 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_profile.mixing_eta_0:_edi_peak_profile.mixing_eta_0:s0:v2-column-structure-collection-path]`
- 1.470 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s0:v4-column-structure-collection-path]`
- 1.470 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure.size_mixing:_edi_microstructure.size_mixing:s1:v2-column-structure-collection-path]`
- 1.460 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a0:_edi_instrument_profile.asym_bb_a0:s1:v3-item-structure-factory-str]`
- 1.450 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s1:v1-column-structure-collection-edi-path]`
- 1.440 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_b1:_edi_instrument_profile.asym_bb_b1:s1:v4-column-structure-collection-edi-path]`
- 1.440 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.broad_gauss_v:_edi_instrument_profile.broad_gauss_v:s0:v0-item-experiment-factory-str]`
- 1.430 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s1:v2-item-experiment-collection-str]`
- 1.410 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s1:v2-item-experiment-collection-path]`
- 1.400 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_correction.calib_d_to_tof_thermal_linear:_edi_instrument_correction.calib_d_to_tof_thermal_linear:s0:v0-item-structure-collection-str]`
- 1.400 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.size_tau:_edi_microstructure_shape.size_tau:s0:v0-item-structure-factory-path]`
- 1.380 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.broad_gauss_u:_edi_instrument_profile.broad_gauss_u:s1:v2-column-structure-collection-str]`
- 1.380 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_gauss_w:_edi_peak_correction.broad_gauss_w:s0:v3-item-structure-collection-path]`
- 1.380 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.rise_time_thermal_0:_edi_peak_correction.rise_time_thermal_0:s0:v0-item-structure-collection-edi-path]`
- 1.370 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.crystallite_larea_3:_edi_microstructure_shape.crystallite_larea_3:s0:v1-item-structure-factory-path]`
- 1.370 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[refln.size_lvol:_edi_refln.size_lvol:s1:v2-item-experiment-collection-str]`
- 1.360 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_gauss_variance:_edi_instrument_profile_table.broad_gauss_variance:s1:v0-column-structure-project]`
- 1.350 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.decay_time_epithermal_0:_edi_peak_correction.decay_time_epithermal_0:s0:v1-item-structure-factory-path]`
- 1.340 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s1:v0-item-structure-collection-path]`
- 1.340 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s1:v4-item-structure-factory-str]`
- 1.340 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s1:v2-item-structure-project]`
- 1.340 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[linked_structure.magnetic_d_min:_edi_linked_structure.magnetic_d_min:s1:v2-item-experiment-collection-path]`
- 1.330 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_gauss_variance:_edi_instrument_profile_table.broad_gauss_variance:s0:v2-column-structure-collection-str]`
- 1.310 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s1:v3-column-structure-project]`
- 1.300 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_bb_a0:_edi_instrument_profile.asym_bb_a0:s1:v1-item-experiment-collection-edi-path]`
- 1.300 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.angle_3:_edi_microstructure_shape.angle_3:s0:v0-item-structure-project]`
- 1.290 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s1:v3-item-structure-project]`
- 1.290 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.d_spacing:_edi_instrument_profile_table.d_spacing:s0:v4-item-structure-factory-str]`
- 1.270 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s0:v4-item-structure-project]`
- 1.260 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_gauss_w:_edi_peak_correction.broad_gauss_w:s0:v2-item-experiment-collection-str]`
- 1.250 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_correction.calib_d_to_tof_linear:_edi_instrument_correction.calib_d_to_tof_linear:s1:v3-column-structure-collection-path]`
- 1.220 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.rise_time_thermal_1:_edi_peak_correction.rise_time_thermal_1:s1:v4-column-structure-factory-str]`
- 1.190 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.angle_1:_edi_microstructure_shape.angle_1:s0:v0-column-structure-collection-edi-path]`
- 1.180 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_thermal_1:_edi_instrument_profile.decay_time_thermal_1:s1:v3-item-structure-project]`
- 1.180 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure.strain_mixing:_edi_microstructure.strain_mixing:s0:v0-item-structure-collection-str]`
- 1.170 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[_peak_correction.*:_peak_correction.*:s0:v4-column-structure-collection-edi-path]`
- 1.170 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s0:v4-item-structure-collection-str]`
- 1.160 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_fcj_sl:_edi_instrument_profile.asym_fcj_sl:s0:v3-item-structure-collection-str]`
- 1.150 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.rise_time_epithermal_1:_edi_instrument_profile.rise_time_epithermal_1:s0:v1-column-structure-collection-str]`
- 1.150 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_gauss_fwhm:_edi_instrument_profile_table.broad_gauss_fwhm:s0:v2-item-experiment-factory-path]`
- 1.130 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[linked_structure.magnetic_d_min_mode:_edi_linked_structure.magnetic_d_min_mode:s0:v2-column-experiment-collection-edi-path]`
- 1.120 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_lorentz_gamma_0:_edi_peak_correction.broad_lorentz_gamma_0:s1:v3-column-structure-project]`
- 1.090 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.rise_alpha:_edi_instrument_profile_table.rise_alpha:s0:v1-item-structure-collection-edi-path]`
- 1.080 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure.size_mixing:_edi_microstructure.size_mixing:s1:v1-item-experiment-collection-edi-path]`
- 1.070 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure.structure_id:_edi_microstructure.structure_id:s1:v0-item-structure-factory-path]`
- 1.060 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.length_1:_edi_microstructure_shape.length_1:s0:v4-item-structure-collection-edi-path]`
- 1.050 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s1:v0-item-structure-collection-edi-path]`
- 1.050 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_shape.length_1:_edi_microstructure_shape.length_1:s1:v0-item-structure-collection-edi-path]`
- 1.040 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.decay_time_thermal_0:_edi_instrument_profile.decay_time_thermal_0:s1:v2-item-structure-factory-str]`
- 1.040 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile_table.broad_lorentz_fwhm:_edi_instrument_profile_table.broad_lorentz_fwhm:s0:v0-item-structure-factory-path]`
- 1.030 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_correction.calib_crossover_width:_edi_instrument_correction.calib_crossover_width:s1:v1-item-structure-factory-path]`
- 1.030 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[peak_correction.broad_gauss_w:_edi_peak_correction.broad_gauss_w:s0:v2-item-structure-factory-str]`
- 1.020 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_profile.asym_fcj_dl:_edi_instrument_profile.asym_fcj_dl:s0:v2-item-structure-factory-path]`
- 1.020 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure_size_coefficient.structure_id:_edi_microstructure_size_coefficient.structure_id:s0:v2-column-structure-factory-path]`
- 1.010 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument.calib_d_to_tof_thermal_offset:_edi_instrument.calib_d_to_tof_thermal_offset:s0:v0-item-structure-factory-str]`
- 1.010 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[microstructure.size_index_h:_edi_microstructure.size_index_h:s0:v4-item-structure-factory-path]`
- 1.000 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_correction.calib_crossover_width:_edi_instrument_correction.calib_crossover_width:s1:v3-item-structure-factory-str]`
- 1.000 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s0:v4-item-experiment-factory-str]`
- 1.000 s — `tests/integration/py/test_cif_import_contract.py::test_every_item_alias_variant_and_absence_has_a_saved_outcome[instrument_file_item.value:_edi_instrument_file_item.value:s1:v4-item-experiment-collection-path]`

### `tests/integration/py/test_parameter_table_notation.py` — 30 breach(es), integration tier

CI run 50517602281 timed the full Qt matrix during fixture setup. The current test requests one native row and omits unrelated data and reflection sections from the HTML report. Keep these records until the revised cases have hosted timings.

- 10.120 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[-1000.0]`
- 10.111 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[0.001]`
- 10.094 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-1000.0-iucr_19]`
- 9.680 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-999.9-iucr_99]`
- 9.580 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[999.9-iucr_99]`
- 9.386 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[1.86515e-10]`
- 9.371 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[-0.000999]`
- 9.182 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[0.000999-iucr_99]`
- 9.107 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[1000.0-iucr_19]`
- 9.053 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[0.000999-iucr_19]`
- 8.856 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[0.001-iucr_19]`
- 8.836 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[1000.0-iucr_99]`
- 8.598 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[-999.9]`
- 8.561 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[1000.0]`
- 8.451 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-0.000999-iucr_19]`
- 7.998 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[-0.001]`
- 7.968 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[0.0]`
- 7.793 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[999.9]`
- 7.198 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[0.000999]`
- 7.087 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-0.000999-iucr_99]`
- 7.047 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[0.001-iucr_99]`
- 6.831 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-0.001-iucr_99]`
- 6.647 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_parameter_table_uses_the_shorter_form[7453675696.0]`
- 6.596 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[999.9-iucr_19]`
- 6.520 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-0.001-iucr_19]`
- 6.331 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-999.9-iucr_19]`
- 6.311 s — `tests/integration/py/test_parameter_table_notation.py::test_actual_app_value_and_su_choose_their_forms_independently[-1000.0-iucr_99]`
- 1.337 s — `tests/integration/py/test_parameter_table_notation.py::test_plain_value_and_start_use_the_shorter_form[0.001-report]`
- 1.057 s — `tests/integration/py/test_parameter_table_notation.py::test_plain_value_and_start_use_the_shorter_form[0.000999-report]`
- 1.009 s — `tests/integration/py/test_parameter_table_notation.py::test_plain_value_and_start_use_the_shorter_form[999.9-model]`

### `tests/system/app/test_release_application_behavior.py` — 5 breach(es), system tier

Each case opens the production app. Timed by CI run 50517602281 on Linux (setup, call and teardown, one test at a time in its part). CI runners are slower than a quiet machine, so this may not breach when measured serially.

- 19.463 s — `tests/system/app/test_release_application_behavior.py::test_release_application_behavior[test_reopen_preserves_first_loaded_axis]`
- 12.245 s — `tests/system/app/test_release_application_behavior.py::test_release_application_behavior[test_supported_series_keeps_axis]`
- 6.079 s — `tests/system/app/test_release_application_behavior.py::test_release_application_behavior[test_first_pattern_copied_into_project]`
- 5.841 s — `tests/system/app/test_release_application_behavior.py::test_release_application_behavior[test_first_pattern_linked_to_external_file]`
- 5.183 s — `tests/system/app/test_release_application_behavior.py::test_release_application_behavior[test_missing_file_calibration_refuses_link]`

### `tests/integration/app/test_web_folder_reopen.py` — 4 breach(es), integration tier

Each case opens the production app and saves a copy. Timed by CI run 50517602281 on Linux (setup, call and teardown, one test at a time in its part). CI runners are slower than a quiet machine, so this may not breach when measured serially.

- 2.615 s — `tests/integration/app/test_web_folder_reopen.py::test_undo_copy_save_keeps_the_last_destination[web-folder]`
- 2.552 s — `tests/integration/app/test_web_folder_reopen.py::test_undo_copy_save_keeps_the_last_destination[web-archive]`
- 2.535 s — `tests/integration/app/test_web_folder_reopen.py::test_undo_copy_save_keeps_the_last_destination[relative-folder]`
- 2.422 s — `tests/integration/app/test_web_folder_reopen.py::test_undo_copy_save_keeps_the_last_destination[in-place]`

### `tests/system/slow/test_fit_sequence_tensor_and_moments.py` — 3 breach(es), system tier

Runs a complete fit sequence in full CI. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 83.660 s — `tests/system/slow/test_fit_sequence_tensor_and_moments.py::test_every_free_parameter_is_fitted_or_held_by_a_rule[pd-neut-tof_ncaf-wish-5bank_start-5]`
- 12.250 s — `tests/system/slow/test_fit_sequence_tensor_and_moments.py::test_moments_set_by_the_magnetic_modes_are_reported`
- 6.380 s — `tests/system/slow/test_fit_sequence_tensor_and_moments.py::test_every_free_parameter_is_fitted_or_held_by_a_rule[pd-neut-tof_cecoal-polaris]`

### `tests/integration/py/test_bond_pair_rules.py` — 2 breach(es), integration tier

Runs the command line twice per case. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 2.480 s — `tests/integration/py/test_bond_pair_rules.py::test_command_line_set_off_reset_and_margin[python]`
- 2.050 s — `tests/integration/py/test_bond_pair_rules.py::test_command_line_set_off_reset_and_margin[native]`

### `tests/integration/py/test_nexus_link_calibration.py` — 2 breach(es), integration tier

Reads linked NeXus calibration files. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 2.730 s — `tests/integration/py/test_nexus_link_calibration.py::test_python_refuses_a_link_without_file_calibration[cw-q_without_wavelength]`
- 1.110 s — `tests/integration/py/test_nexus_link_calibration.py::test_python_refuses_a_link_without_file_calibration[tof-tof_d_without_calibration]`

### `tests/system/py/test_c34_t24_cli_variants.py` — 2 breach(es), system tier

Runs pinned CLI fit variants of the example projects. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 30.660 s — `tests/system/py/test_c34_t24_cli_variants.py::test_every_executing_project_runs_every_pinned_variant_from_project_data[pd-neut-tof_y2cugamn4o12-wish_scan-32p-0]`
- 16.910 s — `tests/system/py/test_c34_t24_cli_variants.py::test_every_executing_project_runs_every_pinned_variant_from_project_data[pd-xray-cwl_sucrose-11bm-0]`

### `tests/system/slow/test_fit_sequence_one_fit.py` — 1 breach(es), system tier

Runs a complete fit sequence in full CI. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 127.170 s — `tests/system/slow/test_fit_sequence_one_fit.py::test_auto_fit_ends_no_worse_than_one_fit_of_its_parameters`

### `tests/system/slow/test_fullprof_magnetic_phase.py` — 2 breach(es), system tier

Computes full magnetic patterns in full CI. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 9.040 s — `tests/system/slow/test_fullprof_magnetic_phase.py::test_a_time_of_flight_window_wholly_excluded_is_not_counted`
- 7.470 s — `tests/system/slow/test_fullprof_magnetic_phase.py::test_a_special_row_centred_outside_the_range_counts_where_it_paints`

### `tests/integration/py/test_table_display.py` — 1 breach(es), integration tier

Builds a full project table. Measured serially by `pixi run per-pr-measure` at edi dev `c7538e82b` (slot D, 2026-12-19); the full timing log was not kept, only these breaches.

- 1.090 s — `tests/integration/py/test_table_display.py::test_shorter_notation_preserves_signed_display_digits`

### `tests/system/py/test_c34_t28_saved_bytes.py` — 1 breach(es), system tier

Saves and compares complete projects. Timed by CI run 50517602281 on Linux (setup, call and teardown, one test at a time in its part). CI runners are slower than a quiet machine, so this may not breach when measured serially.

- 6.968 s — `tests/system/py/test_c34_t28_saved_bytes.py::test_c13_t6_new_projects_have_a_second_save_fixed_point[repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_synthetic-100p/project]`

### `tests/test_shipped_examples_open_quietly.py` — 1 breach(es), system tier

It opens every shipped example once, so it grows with their number. The time is that of `tests/per-pr-runtimes.tsv`.

- 8.500 s — `tests/test_shipped_examples_open_quietly.py::test_no_shipped_example_warns_about_what_a_save_does_not_keep`

### `tests/test_undo_sequence_restores_replaced_rows.py` — 1 breach(es), system tier

It makes several fits of the lead sulfate pattern around one Undo. Measured in a focused serial run on 2026-12-18, as `tests/per-pr-runtimes.tsv` records.

- 5.350 s — `tests/test_undo_sequence_restores_replaced_rows.py::test_undo_after_a_replacement_following_a_prior_fit_stops_at_that_fit`

### `tests/unit/cpp/test_report_model_json.cpp` — 1 breach(es), unit/cpp tier

Recorded in `tests/per-pr-runtimes.tsv`. Its removal needs a faster case or a move to the integration tier.

- 0.341 s — `tests/unit/cpp/test_report_model_json.cpp::A scan report keeps held background values when its dataset cannot be read`

### `tests/system/py/test_dictionary_app_display.py` — 13 breach(es), system tier

Opens the desktop app and reads dictionary fields rendered by the native controls. The measured times are recorded in `tests/per-pr-runtimes.tsv` at dev `d3ccb2665`.

- 26.060 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_pages_follow_dictionary_contract[experiment]`
- 23.110 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[absorption]`
- 20.060 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_pages_follow_dictionary_contract[analysis]`
- 18.030 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[instrument]`
- 17.880 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[preferred_orientation]`
- 15.900 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[background]`
- 15.170 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_pages_follow_dictionary_contract[structure]`
- 14.390 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[fractional]`
- 14.330 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[cell]`
- 14.240 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[occupancy]`
- 14.140 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[linked_structure]`
- 13.540 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_numeric_categories_follow_file_spelling[peak]`
- 11.410 s — `tests/system/py/test_dictionary_app_display.py::test_actual_app_pages_follow_dictionary_contract[report]`

### `tests/system/py/test_e11_t5_dev_native_integration.py` — 10 breach(es), system tier

Runs assistant setup through the desktop app. The measured times are recorded in `tests/per-pr-runtimes.tsv` at dev `d3ccb2665`.
The first row was measured alone on a development machine on 2027-01-01 (1-minute load 0.6 before, at most 0.9 during the run),
not on a CI runner; the time of the next full CI run replaces it. Its shown set-up alone took 127 s of the 200 s it may take.

- 174.230 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_shown_set_up_estimates_once_and_as_one_done_at_once`
- 135.570 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[both]`
- 133.370 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[points]`
- 125.940 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[beam-points]`
- 120.090 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[regions]`
- 118.220 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[beam-covered]`
- 110.400 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[d20-region]`
- 105.220 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_leaves_the_named_points_and_regions_with_shown_and_hidden_actions[beam-none]`
- 20.760 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_whose_regions_leave_no_measured_point_is_refused_before_it_starts[on]`
- 17.020 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_set_up_whose_regions_leave_no_measured_point_is_refused_before_it_starts[off]`

## Breaches measured 2026-12-28 for the release audit

A focused serial Linux `pytest --durations=0` run passed the twelve cases missing in
Actions run `52315699286`, job `161852153868`. Tutorial startup and teardown were
reconciled with the module fixture receipt. Remove each entry when the same check
is measured below its tier bound.

### `integration`

These cases each launch a separate pytest process and check its actual exit code, output, and Actions summary.

- 1.230 s — `tests/integration/py/test_known_red_cadence.py::test_registry_normalizes_only_exact_known_call_failures[nodes3-test_calls[old]-True-1-False-Linux]`
- 1.210 s — `tests/integration/py/test_known_red_cadence.py::test_registry_normalizes_only_exact_known_call_failures[nodes5-test_calls[old]-False-1-False-Linux]`
- 1.190 s — `tests/integration/py/test_known_red_cadence.py::test_registry_normalizes_only_exact_known_call_failures[nodes1-test_calls[new]-True-1-False-Linux]`
- 1.130 s — `tests/integration/py/test_known_red_cadence.py::test_registry_normalizes_only_exact_known_call_failures[nodes6-test_calls[old]-True-1-False-macOS]`
- 1.090 s — `tests/integration/py/test_known_red_cadence.py::test_registry_normalizes_only_exact_known_call_failures[nodes2-test_calls-True-1-True-Linux]`
- 1.070 s — `tests/integration/py/test_known_red_cadence.py::test_registry_normalizes_only_exact_known_call_failures[nodes4-test_setup-True-1-False-Linux]`

### `system`

These cases run the authored Lesson 3.5 field checks in the native Qt host. The module-level startup is accounted for separately.

- 23.740 s — `tests/system/py/test_tutorial_navigation.py::test_written_tutorial_navigation[field_pointer_aims_at_the_input_center:lesson-3.5-30]`
- 21.060 s — `tests/system/py/test_tutorial_navigation.py::test_written_tutorial_navigation[field_pointer_aims_at_the_input_center:lesson-3.5-34]`
- 20.750 s — `tests/system/py/test_tutorial_navigation.py::test_written_tutorial_navigation[field_has_an_explicit_group_and_tab_predecessor:lesson-3.5-30]`
- 20.270 s — `tests/system/py/test_tutorial_navigation.py::test_written_tutorial_navigation[field_has_an_explicit_group_and_tab_predecessor:lesson-3.5-34]`
- 10.040 s — `tests/system/py/test_tutorial_navigation.py::test_written_tutorial_navigation[field_pointer_aims_at_the_input_center:lesson-3.5-37]`
- 7.060 s — `tests/system/py/test_tutorial_navigation.py::test_written_tutorial_navigation[field_has_an_explicit_group_and_tab_predecessor:lesson-3.5-37]`

## Held-value retry replays on Linux

These cases run the production shown Auto fit through the numerical solver and desktop controls.
The per-case JUnit durations include setup, call and teardown on stamped app `d19266adc`.
Each fixture ran in its own serial pytest invocation, with at most two tests-lane app
programs live on the shared machine. Remove a row when the same complete replay
is measured below the 5 s system bound.

- 442.412 s — `tests/system/app/test_shown_fit_held_values.py::test_held_retry_reaches_fit_without_repeating_shown_steps[Co2SiO4-2K-ticked]`
- 278.204 s — `tests/system/app/test_shown_fit_held_values.py::test_held_retry_reaches_fit_without_repeating_shown_steps[Tb2Ti2O7-HEiDi-ticked]`
- 230.058 s — `tests/system/app/test_shown_fit_held_values.py::test_held_retry_reaches_fit_without_repeating_shown_steps[LBCO-HRPT-mixed-site]`

The two unticked cases run the same full project once with visible actions and once quietly.
The passing JUnit times use the same stamped build and include setup, call and teardown.

- 551.346 s — `tests/system/app/test_shown_fit_held_values.py::test_shown_auto_fit_changes_values_only_through_visible_steps[Co2SiO4]`
- 328.886 s — `tests/system/app/test_shown_fit_held_values.py::test_shown_auto_fit_changes_values_only_through_visible_steps[LBCO-HRPT]`

## Shown phase fit replays on Linux

These cases run the native desktop and production solver on stamped app `d088158be`.
The Linux outcome records include setup, call and teardown. The tests lane ran up to two Edi processes at a time.

- 34.374 s — `tests/system/app/test_shown_phase_fit.py::test_held_scales_and_background_leave_the_selected_phase_project_fit_available`
- 180.579 s — `tests/system/app/test_shown_phase_fit.py::test_phase_fit_failure_keeps_its_own_chat_report_and_undo[refusal]`
- 208.802 s — `tests/system/app/test_shown_phase_fit.py::test_phase_fit_failure_keeps_its_own_chat_report_and_undo[error]`
- 64.913 s — `tests/system/app/test_shown_phase_fit.py::test_phase_interruption_cannot_publish_or_move_its_result[stop-worker]`
- 71.783 s — `tests/system/app/test_shown_phase_fit.py::test_phase_interruption_cannot_publish_or_move_its_result[stop-published]`
- 85.728 s — `tests/system/app/test_shown_phase_fit.py::test_phase_interruption_cannot_publish_or_move_its_result[close-worker]`
- 68.416 s — `tests/system/app/test_shown_phase_fit.py::test_phase_interruption_cannot_publish_or_move_its_result[close-published]`
- 97.183 s — `tests/system/app/test_shown_phase_fit.py::test_phase_interruption_cannot_publish_or_move_its_result[open-worker]`
- 92.174 s — `tests/system/app/test_shown_phase_fit.py::test_phase_interruption_cannot_publish_or_move_its_result[open-published]`
- 225.189 s — `tests/system/app/test_shown_phase_fit.py::test_joint_phase_fit_has_one_click_text_and_report_row_per_solver_attempt`
- 48.288 s — `tests/system/app/test_shown_phase_fit.py::test_one_enabled_phase_needs_no_phase_screen[nuclear-only]`
- 52.434 s — `tests/system/app/test_shown_phase_fit.py::test_one_enabled_phase_needs_no_phase_screen[magnetic-only]`

## Assistant draft persistence in 27.1

The stamped Linux app at `a6f11fc5c` provides these setup, call and teardown times.

- 13.277 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_acknowledgement_already_saved_the_newer_draft`
- 15.006 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_connected_acknowledgement_and_return_preserve_the_draft[returned-follow-up]`
- 16.969 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_connected_acknowledgement_and_return_preserve_the_draft[same-text-edit]`
- 14.728 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_draft_quit_preserves_unsent_input[before-acknowledgement]`
- 22.105 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_draft_quit_preserves_unsent_input[lost-connection]`
- 29.861 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_offline_account_switch_preserves_departed_draft_at_quit`
- 35.012 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_offline_clear_retires_draft_owner_before_quit`
- 29.704 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_offline_project_handoff_preserves_departed_draft_at_quit`

## Assistant replacement of a draft saved before connection loss

The unmodified Linux replay on `a6f11fc5c` measures setup, call and teardown.

- 28.419 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_offline_quit_preserves_the_order_of_drafts_from_two_writers[saved-before-loss]`

## Competing draft save and guarded restart input

The unmodified Linux replay on `148403f9c` measures setup, call and teardown.

- 42.123 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_actual_auto_restart_first_send_keeps_original_thread_history_and_inputs_without_manual_connect`
- 18.487 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_actual_no_project_auto_restart_first_send_keeps_original_conversation_without_manual_connect`
- 34.994 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_original_offline_quit_preserves_the_order_of_drafts_from_two_writers[saved-after-loss]`
- 27.436 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_viewed_transcript_survives_only_owned_approved_restart_before_real_account_readiness[account-mismatch]`
- 28.958 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_viewed_transcript_survives_only_owned_approved_restart_before_real_account_readiness[ready]`
- 26.050 s — `tests/system/py/test_e11_t5_dev_native_integration.py::test_viewed_transcript_survives_only_owned_approved_restart_before_real_account_readiness[transport-failure]`

## Shown sidebar edits at different window sizes (2026-12-30)

These five Linux system rows start the native desktop, connect the offline Assistant,
play the visible edit and verify the resulting field. A serial pytest replay on
`bb3c16229` measured each row above the 5 s system bound. Remove each entry when
the same end-to-end witness is measured below 5 s.

- 35.530 s — `tests/system/app/test_shown_steps_low_window.py::test_shown_sidebar_edit_is_reached_without_wheel_reversal[1400x1000]`
- 34.010 s — `tests/system/app/test_shown_steps_low_window.py::test_shown_sidebar_edit_is_reached_without_wheel_reversal[800x765]`
- 32.980 s — `tests/system/app/test_shown_steps_low_window.py::test_shown_sidebar_edit_is_reached_without_wheel_reversal[800x845]`
- 32.000 s — `tests/system/app/test_shown_steps_low_window.py::test_shown_sidebar_edit_is_reached_without_wheel_reversal[800x640]`
- 31.440 s — `tests/system/app/test_shown_steps_low_window.py::test_shown_sidebar_edit_is_reached_without_wheel_reversal[800x800]`

## Shown Create dismissal and typing deadline (2026-12-31)

The four native desktop rows drive the ordinary dialog while a long Description
is still being typed. The deadline case waits for the application's own bound
and checks its saved project and real reply. A serial, focused Linux measurement
of each case gave these times. Remove each exception after
the same behavior is measured below 5 s.

- 93.110 s — `tests/system/py/test_assistant_shown_create_dismissal.py::test_shown_create_deadline_still_creates_the_requested_project`
- 26.050 s — `tests/system/py/test_assistant_shown_create_dismissal.py::test_user_dismisses_shown_create_during_description[cancel]`
- 24.590 s — `tests/system/py/test_assistant_shown_create_dismissal.py::test_user_dismisses_shown_create_during_description[escape]`
- 23.300 s — `tests/system/py/test_assistant_shown_create_dismissal.py::test_user_dismisses_shown_create_during_description[outside]`
