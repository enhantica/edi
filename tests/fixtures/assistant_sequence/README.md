# Assistant fit comparisons

The fit starts come from the CLI catalogue. Its per-case `expected.json` holds
the parameter and factor tolerances. The archived FullProf inputs and outputs
in `knowledge/fitting/fullprof` provide the independent references.

For the three single-pattern powder comparisons, use the observations and
uncertainties in FullProf's input and the calculated intensity in the profile.
For 5C2, use the observed, calculated and uncertainty columns of the reflection
list. For Taurine, use the selected-reflection totals from the comparison plan.
The reduced objective divides by the matched observation count minus the
independent free count. Only the quantities with a matched reference are used
in the science comparison.

The BEER profiles carry calculated intensity to three decimal places and
time of flight to four. Match against the single-precision time coordinate
used by FullProf, retaining the intensity and uncertainty from the original
data. Use the project's exclusion ranges and positive uncertainties, then
pool with the two recorded weights as written. The closed-form control
checks that the absolute weight scale is retained.

The mixed neutron and X-ray start has a different asymmetry model from
FullProf. Its independent comparison covers the pooled Rwp and free count.
Its reduced objective and fitted values have no like-for-like reference in
this variant. The asymmetry-off variant uses the separately replayed FullProf profiles.
Earlier edi terminal values in the catalogue are labelled regression pins.

The [capture manifest](capture-manifest.json) requires recordings for the
seven prep cases through ChatGPT with GPT-6.2 Sol at medium effort, captured on
the task VM. Place each normalized recording in its case directory as
`chatgpt.json` using the `edi.assistant-matrix-recording/1` schema. The recording
includes the case, provider, model, effort, edi and crysta revisions
(`edi_revision` and `crysta_revision`), runtime pin, instruction digest,
`fixture_digest`, `sequence_version`, ordered tool calls and final `report`.
The standard fit call keeps its `arguments` and complete `reply`, including
the structured `report` and verbatim `report_table`.

The manifest marks Claude and GitHub Copilot as **not yet captured** for each
case. ADR-0124 records the same status in its provider comparison section.
Their offline adapter checks remain part of the suite. Copilot uses ACP by
default while the headless trial is pending.
