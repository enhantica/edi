# Fit eligibility witnesses

`inputs.py` authors small projects directly. The cubic witness declares P m -3 m,
whose metric ties the three lengths and fixes the angles. The triclinic witness
leaves all six cell degrees independent. Integrated-reflection inputs declare
intensities; powder inputs additionally declare positions and profile samples.
Unlinked, disabled, measured and data-free variants isolate the fit context.
The expected reasons come from the declared fit-policy contract and these input
relations, independently of either engine's output.

Run `python tests/fixtures/fittability/generate_inputs.py` to regenerate the
visible projects used by the native and real Qt observations.

`saved-main.json` is explicitly a **regression pin from main**, not a scientific
oracle. Its `source_commit` records the engine tree used. `saved_reference.py`
loads the committed project and fixture inventory and freezes each saved file's
SHA-256 under both `iucr_19` and `iucr_99`. It normalizes only the enumerated
wall-clock fields. Inputs refused by main, or carrying a blocked free choice,
are listed in `excluded`. The fitted extinction witness also requires the
constrained crystal radius to carry a nonzero propagated uncertainty.
Regenerate only against the recorded main tree, with the matching built API:
`python tests/fixtures/fittability/saved_reference.py --api <api> --output tests/fixtures/fittability/saved-main.json`.

The table-display project also carries its fixture helper as a copied asset. After an
intentional helper change, use `PYTHONPATH=. python tests/fixtures/fittability/adapt_saved_pins.py --before-helper <previous-metadata_bytes.py>`. This reproduces the historical helper
hash, requires its saved bytes to equal its current source, and refuses any other
saved path or byte change under either uncertainty rule, using the existing checked
layout projection. The original baseline stays unchanged. A later helper edit must
match the current pin and its existing transition before advancing that transition
to the new asset hash; git retains each earlier endpoint.

The category and text-format adaptation keeps all current and original byte pins
and transition seals unchanged. Its layout adapter must recover their complete
hashes, after the existing clock, unsupported-free and fitted-number checks.
The fitted-value tolerances remain unchanged, and raw saved files are also
checked for current spacing. Verified pre-order EDI bytes supply layout metadata;
quoted descriptions may use the independently checked semicolon spelling with
the same paragraph values. See the project_categories fixture README for the
visible generator and its strict capture requirements.

A copied-helper update now validates every earlier transition in order and appends its new
endpoint. It never rewrites an older transition. The checked stop-rule projection retains
an omitted legacy chi-square value; an explicit Shift/s.u. input must still be written as such.


The fitted-byte witness explicitly uses its original ladder/chi-square-change
solver conditions. Its original iterations, fitted values, uncertainties and
whole-file hashes stay unchanged. New stop-diagnostic scalars first have to
match the real result at serialization precision, uniquely and finitely; only
those later fields and the now-explicit historical solver selectors leave the
in-memory historical comparison. The actual saved record is never rewritten.

The calculated reflection-intensity column is also a derived fitted output. Its
cross-build/platform comparison uses the numeric bound of crysta's fit report, as
the other fitted outputs; row identities, Miller indices, measured data, inclusion
status, column order and every remaining file byte stay exact. The historical
spelling is restored only after every derived value passes that check, and the
original complete-file hash must still be recovered. The saved files are never
rewritten by this projection.

`fitted-experiment-main.json` recovers the two original experiment documents by
their existing `saved-main.json` SHA-256 anchors. It introduces no new numeric pin
or changed endpoint. `freeze_fitted_experiment.py` refuses any candidate whose
entire bytes do not match those original hashes, including an extra newline.

The retained public release advances only labelled saved-byte regressions using
`python -m tests.fixtures.fittability.advance_release_pins --seal <committed-report.json>
--capture <retained-release-result.json> --parameters <sealed-equivalence.json>
--measurements <sealed-measured-loops.json>`.
The reports must match their committed SHA-256 seals and cover the same complete
case set. The current extension is never imported by this generator. The ordered
transition retains every original endpoint and adds hashes for newly copied helper
assets. Before: invented starting uncertainties, omitted undefined phase-fraction
uncertainties and the preceding serializer's last uncertainty bits. After: empty
free markers, explicit `(nan)` for undefined derived uncertainties, and the released
serializer's byte spelling. Independently sealed parameter/free-flag equivalence
and measured-input checks justify this regression-only update; physical references
and fitted-value tolerances remain unchanged.
