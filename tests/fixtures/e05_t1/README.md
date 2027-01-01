# CLI fit reference

`generate.py` executes `python -m edi fit` on private copies of every registered
measured single/joint CLI project. Calculation-only simulations have no fit-result record;
their separate calculation references cover them. `cli.json`, `cli.hpp` and the full `.record` files freeze
that independent surface's fitted values, e.s.d.s, chi-square, status and iterations.
The manifest names the producer and SDK heads and hashes each input. No app or
FitJob result supplies an expectation. Elapsed times are provenance, never parity
expectations. Comparison uses the existing machine-record parity tolerance:
absolute 5e-10 and relative 5e-9 (`test_c09_t9_output_contract_and_cli.py`).

The core fit-stream tests exercise FitJob next to LivePreview. The
initial executable interface follows LivePreview's calling-thread pattern:
`FitJob(Project&, work::Worker&, Hooks, Seams = {})`, `start()`, `cancel()` and
`running()`. Hooks carry `started(const FitPreamble&)`,
`iterated(const IterationRecord&)`, optional `frame(const FitFrame&)`, and
`finished(const FitReport&)`. `FitReport` carries `status`, optional `result`
(`FitResultBase`) and `refusal` (string). The final hook runs after atomic
write-back to the live project, or after refusal/supersession without write-back.
The optional test-only `Seams.polled(int)` observes the engine's cancel check
before the worker's token is read; production leaves it empty. Tests cancel the
actual worker token at a controlled check. Equivalent interfaces can be adapted.

The app gates click the production `fitting.start` control and observe
`ProjectViewModel.fit`: `running`, `status`, `iterations`, `goodnessOfFit` and
`results`. They use the app-bar Undo arrow and the actual `fit.results` dialog;
its Qt standard OK button closes it. Displayed metrics are compared at their
presentation precision (chi-square two decimals, Rwp four), while saved values
and parameters retain the machine parity tolerance. The CLI capture trace reads
parameters when the CLI's own `_fit` hands the ended fit to the save, which rounds
the values; `--refit` renews every record after an engine change. `--saved` renews only the saved factors, regression pins of edi's own save, and refuses a fit that ends elsewhere than the reference. It invokes the normal CLI entry point and performs no additional fit.

The codec input is independent: `_fit_result` names come from diffraction-lib
`develop`, `src/easydiffraction/analysis/categories/fit_result/{base,lsq}.py`;
`analysis.py` defines objective chi_square and degrees of freedom. Synthetic time
123.375 tests the seconds conversion away from identity. CLI/app saves require
present positive time; they never compare a run's duration with a fixture's time.
Legacy committed projects remain inputs, with no changed committed project bytes.

`generate_stops.py` adds CLI-derived MaxIter and NoStep witnesses. Its documented
input edits create new projects under this fixture directory; no existing saved
project bytes change. The range-color gate uses the untouched input's
`ParameterSpec.range` with full-precision CLI fitted values, including the
negative displacement of `pd-neut-cwl_yap-spodi_3k`, and inspects the actual rendered value-cell color.

App timing captures owner-thread queued deliveries and animation timer work,
including the synchronous UI work they cause. Reports preserve raw samples and
feed `tools/ci/latency_bank.py --check`; an unbanked hand host only reports, while
a runner requires committed bank rows. Animation endpoint comparisons are
explicit regression checks against the prior instant presentation path.

`generate_refusal.py` commits a measured project with every parameter fixed and
the CLI's actual error report. Unlike a malformed file, it opens and calculates
before the fit fails. The popup Rwp comparison honors declared percent units
(the diffraction-lib `fit_helpers/reporting.py` convention multiplies by 100),
using two decimals for percent or four for a raw fraction.

Parameter-count oracle: `model_counts.json` comes from diffraction-lib
`Analysis._selected_parameters_for_fit`, never edi's all-family parameter walk.
The generator keeps the external count and selected names separately from the
engine-model projection: fixed TOF bank geometry is excluded; the declared TOF
coefficient slots and cylinder absorption fields, and CW asymmetry parameter
slots, follow the engine's declared model contract.
The external library commit, analysis source hash and every projection are
recorded. `generate_model_counts.py` runs in diffraction-lib's environment on
private copies; reader/backend labels are adapted, with model values unchanged.
Crysta's `generate.py` exports the two matching corpus cases from edi's fixture
directory. Before: `len(cli.json parameters)` (LBCO 61, NCAF three-bank 158).
After: the selected engine model (44 and 155), including fixed parameters.
All CLI values, uncertainties and the original project input bytes are retained.

`generate.py --only <new-project-id>` appends a newly registered single/joint
CLI oracle while retaining every existing case byte for byte. The appended case
names the actual imported artifact's linked engine source. The generator adds
`pd-xray-cwl_lif_single`; its two free polarization parameters are
fitted using the current engine. The independent selected-model count comes from
the same diffraction-lib selection and documented projection as the earlier cases.

The registered Chebyshev CeCoAl, polynomial PEARL and polynomial LaB6
examples append their author-time CLI records and native references without
replacing earlier oracles. The count generator's `--only` mode preserves prior
rows. Its external diffraction-lib selection maps the plain-power coefficient
storage to Chebyshev storage for counting only, supplies explicit term IDs, and
retains all coefficient values/free flags; it performs no fit or basis evaluation.
The manifest records that adaptation and retains previous provenance.

`background_projects.py` authors small closed-form inputs with independent
background declarations. The system gate crosses the public native fit/report,
delegated save, reload and historical-settings boundaries for all models and
mixed banks; it uses the prior line-segment path as a control.
For a publication-only metadata update, run
`python tests/fixtures/e05_t1/generate_model_counts.py --public-metadata`.
It removes private citations while retaining every scientific case byte and
the independent reference commit and source digest.

The registered YAP single-fit example is appended with the same visible
`generate.py --only` CLI capture and `generate_model_counts.py --only` independent
selection. Every previous CLI case, full record, native-header row and selected
parameter row is retained. The new case records its actual linked SDK, input
digests and authoring CLI head; the count retains the frozen external source and
raw selected names alongside the existing model projection. The inventory gate
requires the registered single/joint set in all three inventories, and refuses
omissions and duplicate CLI rows. No numerical tolerance changes.

The YAP `cli.json` stderr expectation follows the owner's 2026-11-24
diagnostic spelling. The Al1 warning uses `Al2O3.atom_site.Al1.adp_iso`.
The saved input, captured fit record, producer identity and independent
model-count reference retain their original provenance.

The doublet and absorption extension updates the LiF capture with `generate.py --update pd-xray-cwl_lif_single`
and adds `pd-xray-cwl_pbso4-lab_round-robin` with `--only`. These are explicitly
labelled CLI wiring regression pins from an actual private-copy CLI fit, not
physics oracles. The update requires changed complete input hashes and retains
every other case and full record. The authoring artifact is a DEV-only diagnostic
linked to Crysta `8b0c8c81`; it does not establish published-SDK qualification.

`generate_model_counts.py` uses the same frozen diffraction-lib `0d9f10e4`
selection method, with native CW profile labels adapted to that reader's enum and
existing background IDs preserved. Its declared-model projection includes all
eight X-ray instrument slots: the prior polarization pair and the doublet pair
beyond the external reader's four CW slots. The plain Npr5 shape projects X/Y
identities to eta0/eta1 for counting only, without a coefficient conversion or a
fit. Selected active-model counts are LiF 31 and PbSO4 56; the raw external counts
are 27 and 52. The full all-profile `Project.parameters` walk is not this selection.
These values come from the committed count generator and its frozen external
source, never a native parameter walk. All twenty unrelated CLI/count rows and
full records remain intact.

The LBCO HRPT Le Bail and PbSO4 lab Pawley records each come from one private-copy
`generate.py --only` capture. These records pin CLI wiring and supply codec
inputs. The corresponding published `expected.json` files supply the separate
FullProf numerical references, which the registered CLI variant tests exercise.
`append_extraction_model_counts.py` projects the frozen external selections
onto the declared inputs. LBCO keeps its four atom sites and drops the removed
orientation and absorption fields. PbSO4 keeps the lab profile and six cell
slots and omits the atom sites. The count covers the starting model and its
fixed fields. Intensities generated during the fit are outside that count.

The stop-classification inputs in `stop_projects.py` separate a zero-gain
column from a blocked improving step. The former retains
the old zero-occupancy, free-ADP recipe and now expects convergence. The latter
has three observations of -1 with unit uncertainty. All occupancies are zero;
both line-segment endpoints equal the sole free ADP driver x, initially zero.
Thus r = (x+1, x+1, x+1), g = 3, H = 3, and the predicted gain is 3 at x = 0,
well above the chi-square tolerance times chi-square, 3e-6. The same driver sets
the March random fraction, whose domain is [0, 1]. Every damped improving step
is negative and is rejected by that domain, leaving chi-square 3 and reduced
chi-square 3/2. No engine output defines these closed-form expectations.
The historical codec-only `nostep` string remains a separate retention control.

Run `python tests/fixtures/e05_t1/generate_stops.py --only nostep` to regenerate
the app's real CLI record and input hashes while retaining its MaxIter witness.
CLI-produced values and uncertainties are regression pins; the generator
records the imported artifact's actual pinned SDK separately from the earlier
MaxIter capture's provenance.

The magnetic `pd-neut-cwl_cosio-d20_2k` case is appended with
`python tests/fixtures/e05_t1/generate.py --only pd-neut-cwl_cosio-d20_2k`.
Its CLI record is a wiring regression pin. The independent selected-model count comes from
`PYTHONPATH=. python tests/fixtures/e05_t1/append_magnetic_model_count.py`: the frozen external
60-slot nuclear CoSiO selection retains the same six isotropic sites; 14 background ordinates
become 16, the declared FCJ pair and Hewat mu_r add three slots, and ADR-0108 adds two
three-component moments and the one active dipole C2. Thus 60 - 14 + 16 + 2 + 1 + 6 + 1 = 72.
The generator authenticates that topology from the input text. No native parameter walk,
fit result or serializer supplies the count; every earlier CLI/count row remains intact.


The schema projection preserves the captured machine record without rerunning its fit.
The original numeric/input/producer provenance above is retained; the wire-only
projection and unavailable stop metadata are documented in
[the machine report schema projection](../c06_t8/README.md).


Historical input authentication handles ADR-0123's retired zero ABSCOR2 fields through a narrow mapping,
with active and unrelated byte changes refused. ADR-0125 changed the default algorithm, so private CLI copies
explicitly declare the captured fixture's descent rather than inheriting that new default. Iteration serialization
checks the actual producing run; the retained named model projection excludes only ADR-0123's retired slots.
No profile metric is re-captured or promoted to an independent accuracy reference by these adaptations.

The real CLI paths run as two bounded workflows: fit/save/reopen and fit/save/Undo. Each performs the
complete fit-result and bank checks before its final action. The independent CIF reader inspects bank loops
without Python-tokenizing unrelated correlation rows; no native save/load behavior is mocked.

The Ho2BaCuO5 WISH case uses the ordinary CLI capture for its wiring pin.
`append_wish_model_count.py` projects the two phases and four banks from the
FullProf project independently of the fit. It counts every declared slot,
including fixed and dependent parameters. The WISH Save witness checks the
declared magnetic and displacive mode values at their original precision,
and checks the magnetic moments from the saved basis and rounded cell.

The two Ceria round-robin records use the same private-copy CLI capture.
Run `generate.py --only` for `pd-xray-cwl_ceo2-round-robin` and
`pd-xray-cwl_ceo2-round-robin_sample`, then run `append_ceria_model_counts.py`.
The count comes from the saved model declarations parsed by Gemmi. The joint
case has 77 slots (two 16-slot phases and banks of 20 and 25). The locked sample
has 41 slots (one 16-slot phase and a 25-slot bank). The machine records are
CLI regression pins.
