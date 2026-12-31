# 0049. Single-crystal experiments

- **Status:** Accepted
- **Date:** 2026-10-22
- **Implementation:** ✅ Implemented — single crystals at constant wavelength and by time of flight load, calculate,
  fit, save, show their chart and table and appear in the report, in the app, the command line and Python; a new
  experiment loads reflection files
- **Priority:** High

## Context

crysta computes single crystals: measured reflections instead of a pattern, F²calc = scale · y · |F|² per reflection
with a Becker–Coppens extinction y, and a fit of F² weighted by 1/su². edi reads and shows experiments itself and asks
crysta to calculate them (ADR-0003), so a single crystal needs a model, a reader and views here too.

## Decision

1. **Model.** An experiment whose `_experiment_type.sample_form` is `single crystal` holds `reflections` (h, k, l, the
   measured F² and its su, a wavelength per reflection for time of flight, and the calculated F² with d and
   sinθ/λ beside them) and `extinction` (type, mosaic distribution, domain radius, mosaic spread). It has no `data` pattern, profile,
   background, excluded regions, absorption or preferred orientation. Until it holds a reflection it is data-free,
   as a powder experiment without measured data is: made so, saved without a `_refln` loop (crysta's writer), and
   read back data-free from a missing loop or one without rows, so its type stays editable after any number of
   saves; its loaded reflections make it measured and fix its type.
2. **File.** The reader takes the `_refln` loop's measured columns and the `_extinction` category; the save goes
   through crysta's writer as every save does.
3. **Calculation and fit.** The adapter converts a single crystal to crysta's single-crystal form; a calculation
   publishes the calculated F² per reflection, and a fit runs crysta's single-crystal residual. A calculation first
   admits each single crystal's reflection table by crysta's rule (one value of each column per reflection): a
   malformed table is refused by name, and every computed column and the geometry stay as they were. ADR 0016's
   rule that a refused calculation clears every experiment's computed categories holds once the calculation starts.
4. **Views.** For a single crystal the Experiment and Analysis pages show, where the pattern chart was, a chart of
   F²calc against F²meas (each reflection a point with its su bar, and the y = x line) over a table of h, k, l,
   F²meas, su, F²calc and (F²meas − F²calc)/su. The sidebar shows Extinction and leaves out the pattern-only groups.
   A project of several single crystals has a Stacked tab with all of them on one such chart, each in its colour.
   With the app setting "Highlight the selected dataset" on (the default; one setting for every chart of several
   datasets), the selected experiment is drawn on top and the others faded to 30 %; off, all are drawn alike and the
   legend shows the selected one bold in the accent colour. Hovering a point names its experiment and h k l, and a
   click selects that experiment.
   The Extinction group has a type selector like Absorption's: None, Isotropic Becker–Coppens type I, type II and
   mixed. It shows only the selected type's fields, on one line: nothing for None; for every Becker–Coppens type the
   crystal radius in mm (the crystal as a sphere, whose mean path the extinction reads; 1 mm until set), a descriptor
   that is edited, saved and loaded but never fitted, so it has no Analysis row and no fit toggle; then the mosaic
   distribution (Gaussian or Lorentzian), which every Becker–Coppens type has because it selects the secondary
   extinction's coefficients, type II's included; then the mosaic spread for type I, the domain radius for type II,
   both for mixed. A new single crystal starts
   at None, and a file without `_extinction.type` reads as None. The mosaic spread is Becker–Coppens' g in rad⁻¹, the
   inverse width of the mosaic distribution (larger is narrower), shown as a plain number like any other parameter;
   the domain radius is in μm. edi reads no other spelling of either (no CrysPy arc-minute value). The Larson types
   show their coefficient, or the anisotropic tensor's six coefficients on one line. The selector's labels end in
   "(analytical)" for the Becker–Coppens types and "(empirical)" for the Larson types; the file tokens and the
   report keep the plain names.
5. **Report.** The report model carries a single crystal's reflections for its chart instead of a pattern, so the
   Report page, the HTML and the PDF draw the same chart, with R(F²) and wR(F²) in its title and in the fit result.
   The experiment's section lists the reflection file and count, the extinction, and every reflection with its
   calculated F² and normalised residual.
6. **Simulation.** A constant-wavelength single crystal without measured reflections may hold a resolution limit,
   `_data_range.sin_theta_over_lambda_max`, read, saved and passed to crysta like any other item;
   it then calculates the reflections its space group allows up to the limit. Their Miller indices come back with the
   calculated columns (`generated_index_h` … `_l`), since the experiment holds no measured rows. Python reaches the
   limit as `experiment.data_range.sin_theta_over_lambda_max` (diffraction-lib's `ScDataRange`; None on a powder),
   and `experiment.refln` lists the generated reflections. Loading measured reflections clears the limit.
   A constant-wavelength single crystal created without data, in the app (Create, or a sample form switched to single
   crystal) or by `simulation_experiment`, starts with the limit 0.5 Å⁻¹ (d down to 1 Å, reached by wavelengths up
   to 2 Å), so its Pattern tab shows the calculated reflections at once.

## Consequences

- A single crystal is one more experiment kind in the same project shape; the pattern paths check for it first.
- Its examples join the app's example list as refinements.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| A separate experiment class in a heterogeneous collection | Deferred: every holder of the experiment collection would change, with nothing gained in what is shown |
| Draw the chart in the pattern chart component | Rejected: its axes, series and toolbar are a pattern's; a scatter of two intensities shares little with them |


## Native single-crystal chart procedures

ApplicationInfo executes SingleCrystalChart's model/hidden/range projections, report range and used/unused point splitting, legend and redraw/diagonal sequencing, model-change notifications, nearest-reflection/hover projection and pointer zoom/pan/pick transactions. The first owners remain SingleCrystalReflectionModel in experiment_models and the core reflection/presentation functions; they supply scientific values, uncertainties, calculated/used flags, hover data and native layers. Existing chart fields retain hidden rows, zoom, revision and pointer state. No reflection model, scientific conversion, result store or controller is duplicated.

The current VM retains script arrays, custom iteration/spread, getter/method/context access, callback captures and arity, coercion, finite/range checks and setter/reentry order. Spread extrema call the pinned VM's actual spread-call operation. Report and live points keep their original admission, reads and dimming; model notifications still advance the original revision before redraw. Pattern and single-crystal hover placement share the exact preceding native rule without a duplicate text write. QML retains visual QtGraphs/layer/delegate declarations, bindings and named one-call forwarding surfaces. Complete compilation and scientific, input, lifecycle, report, reentry and error verification follows the complete source migration.
