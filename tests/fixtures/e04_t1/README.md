# acceptance fixtures and runner contract

## The tables of the example projects

`python -m tests.fixtures.e04_t1.example_table` makes three files from project files, in
one run of a few seconds, from the fixed copies under `tests/fixtures/projects`. Only the examples built
into the app (`_lesson_starts` in `app/CMakeLists.txt`) are read for the last one as they are now, under
`docs/user/cli`: the tested app opens those, and the others from the fixed copies. Run it after an example changes; never edit the files
by hand. `test_e04_t1_app_contract.py` makes them again and compares.

- `oracle.js`: for every registered project with text files, its title, analysis fields, structures,
  experiments, scan files and the warnings its opening gives (`projects`); every field of every
  experiment (`corpus`); and three projects with every field and row (`examples`).
- `display_oracle.js`: the texts of the read-only fields of each page.
- `app_selection.js`: the examples the app lists, in order, and the rows of `projects` and `corpus` for
  those built into it. The cases that open an example through its row take every other one from `oracle.js`.

gemmi reads the files. No value comes from the app or the engine:

- Cell lengths and angles in the report are rounded by the IUCr reference in `../report_units`.
- Space-group numbers and crystal systems are gemmi's. A file that names no setting shows CrySPY's
  default (`b37f9f31`, `function_2_space_group`).
- The fields of each peak shape are those of diffraction-lib `0ffba46f` (`generate.py`). A size,
  strain or second-wavelength field a file leaves out is a fixed zero.
- Measured data files follow the written rule for their uncertainties:
  a scan drops negative intensities that have no uncertainty of their own, a point without a usable uncertainty stays with 0, and a file
  without an uncertainty column takes the square root of the intensity.
- `eta-project`, `gaussian-project` and `lorentzian-project` hold the peak shapes no example uses.

The three `pd-neut-cwl_lbco-hrpt` forms whose data are not text (`_h5`, `_nexus`, `_web`) are not in
the tables.

The app acceptance tier is `tests/unit/app`. Build its `test_*.cpp` support sources
into the Qt Quick Test runner (AUTOMOC), linked to the same registered `edi.app`
module and engine setup the production host uses. Run its `tst_*.qml` files with
Qt Quick Test. The support module is test-only: never link it into `edi_app`.
`app-build` builds the runner; `app-test` runs it and refuses zero executed cases.

The screenshot comparator acceptance cases run the production
`edi_app_ui_compare --actual DIR --expected DIR --diff DIR`. Set
`EDI_APP_UI_COMPARE` if the built executable is outside `build/app/app` or
`build/app`. The expected set is one platform-independent baseline, labelled as an edi
regression pin. Compare its appearance side by side with the original screenshots.

The comparator uses luminance SSIM: 8×8 windows, aggregated over 32×32 tiles; minimum tile
0.90, whole image 0.98. The synthetic comparator inputs exercise identical
images, small luminance changes, a mean-only failure and a tile-only failure, plus
missing and differently sized images. Constant-field SSIM has a closed form;
its provenance is the comment beside the cases. A single pixel is no longer
claimed to fail. The baseline includes the loaded-experiment state 26 and the
X-ray state 27, and About as state 28. State 25 captures the stable TOF report (`25-report-tof`);
the monospace Text-tab captures remain states 09, 23 and 24. The gate requires
their explicit filenames as well as the complete numbered range 01 through 28.

The calculated Text in `23-experiment-text` and three report Text captures
(`t2-05`, `t2-09`, `t2-10`) no longer contains the retired source commit and
input fingerprint lines. The app acceptance case compares Text with the
separately generated Python writer reference at this build. Writer bytes,
including the absence of those lines, column declarations, row order, spacing,
measured values and current structure categories, remain exact. Only calculated
numeric columns in `_data`, `_refln`, `_expanded_atom_site.cartn_x/y/z`, and
`_geom_bond.distance` admit a 1e-12 relative or absolute difference: the same
calculation can finish with different last digits across operating systems;
material numeric changes fail. Structure identifiers, labels, symmetry codes,
fractional coordinates, occupancies, row order and spacing remain byte-exact.
Regenerate the reference JSON
with `generate_reference.py` when calculation output or the saved schema changes.

The runtime escape driver uses `EDI_APP_TEST_RUNNER` (default
`build/app/app/edi_app_tests`) and `EDI_APP_QMLLINT` (default the app environment's
qmllint). `QML_IMPORT_PATH` must include the same generated modules the production
lint uses. The test runner must forward the standard Qt Quick Test `-input` and
`-o` arguments. Negative fixture names deliberately lack the `tst_` prefix, so the
normal app suite does not collect intentionally failing cases.

`generate_reference.py OUTPUT` supplies live, separate-surface wiring references
using unchanged Python calculation and save behavior. The runner receives the
output directory through `EDI_ACCEPTANCE_REFERENCE`; these are wiring references,
not independent physics goldens. Python selector behavior is retained.

For real Examples clicks, the Project page exposes these stable demo targets:
`group.examples` (expand the group), `examples.list` (the gui-components TableView,
which is a ListView), and `examples.open.<registry-id>` (each row's open control).
The gate scrolls the base view to each row, clicks the control and visits every
workflow page with Qt warnings fatal. Text panes and the report must render the
loaded data. Whole-directory opening retains inferred types; the separate
add-experiment tests continue to require every declared type axis.

Generate the additional small inputs with `generate_amendments.py`: LiF structure/experiment values
come from the committed fixture, with synthetic observations; the
editable project copies LBCO with a declared custom neutron length. These inputs
are selector/editing witnesses, not physics goldens. The additional legacy
minimizer spelling exercises the same library warning path as scan-3f. The probe
observes `std::cerr` in an independent `edi::load_project` call; the app must show
the diagnostic, display the effective `crysta` minimizer, and preserve the stored
legacy token in Text. Qt warnings are still fatal.
If the visible warning is modal, its close control is `warning.dismiss`.

Library-settable properties and table roles are writable through the typed
view-model and the visible editor. `StructureViewModel.scatteringLengths` is a
typed model with `typeSymbol` and `lengthFm` roles. The stable UI targets added
for this coverage are `group.<category_id>` on every category group (the group header/container, with its
content as descendants), `spaceGroup.nameHM`, `spaceGroup.coordSystemCode`,
`atomSite.label.<row>`, `atomSite.typeSymbol.<row>`, `atomSite.adpIso.<row>`,
`scatteringLength.lengthFm.<row>`, `background.position.<row>`,
`excludedRegion.start.<row>`, `excludedRegion.end.<row>`,
`preferredOrientation.indexH.<row>` / `indexK` / `indexL`,
`minimizer.maxIterations`, `minimizer.chiSquareTolerance`, and `peak.<edi_leaf>`.
Targets for editable scalars/columns are the actual text editor (`readOnly == false`); indices start at zero. The selectors `background.type` and
`scatteringSource.<edi_leaf>` expose their typed option models with token roles.
Labels may be human-readable; the selected value must represent the stored token.
Asymmetry fields and cutoff are descendants of the peak group, and ADP columns
are descendants of atom sites; neither creates a separate group.
The separate block-list actions use `group.structures` and `group.experiments`
if they are rendered as groups. Every visible category group is inventoried
across Basic and Extras, including duplicates and unrecognised category ids.

The final Report direction supersedes the interim placeholder. `report.text`
is a standard QML Text/TextArea with RichText formatting. It presents Crystal
data (structure names, space group, cell lengths and angles), Data collection
(experiment names, measured ranges and point counts), and Refinement
(effective minimizer). Expectations are frozen
from the committed input files, including analysis blocks; no app output is an
oracle. The content contains no script, plot or embedded browser. No WebEngine
or WebView module may be imported or linked.

The gate observes ComboBox's native content-item text and the native TextInput
text of fields, including visibility, opacity and glyph colour. Model/options,
`currentIndex`, `fieldValue` and `displayText` are not display oracles. Deliberate
blank/wrong content with a correct model/index, hidden text and invisible glyphs
must fail the same observer. Disabled actions that do not present loaded data
(save, undo, fitting and export) remain under the existing workflow contract.

supersedes the live-reference paragraph above: `reference/` is now
committed. Generated once on edi `9dd2a9c` with
`python tests/fixtures/e04_t1/generate_reference.py tests/fixtures/e04_t1/reference`,
it contains **wiring regression pins**, including calculated arrays and saved
text, not independent physics goldens. The Qt support reader defaults to that
committed directory. No Python generator runs during GUI testing. Source-driven
loop/structure expectations remain the independent oracles; these retained pins
only guard cross-surface agreement with the frozen pre-change behavior.
also moves cutoff to Extras → peak; the old Basic-peak expectation is
superseded while FCJ stays in Basic → peak.

re-freezes the wiring regression JSON through `generate_reference.py`
against edi `e6579e64` and pinned crysta SDK `build-417ffe01`. The generated
axes and calculated arrays are unchanged; exactly the three experiment texts
gain `_calculator.type crysta` and its block separator. All other saved-text
bytes stay exact. Provenance: `<author-runs>/-seq8-generator.log`.

The same generator supplies separate Gaussian and Lorentzian measured inputs:
FullProf Npr 0 and 1 use the Caglioti U/V/W width with mixing fixed to 0 and 1.
They carry no eta or TCH X/Y slots. The category oracle therefore retains every
current constant-wavelength and time-of-flight family in its exact coverage check.

The three separate profile inputs declare the saved LiF example's nontrivial
X-ray polarization pair (coefficient 0.4, monochromator two-theta 20 degrees),
so its displayed fields and values are witnessed by explicit input rather than
an inferred engine default.

The project actor scopes known parametrized leaf checks to their selected native
project cases. Requests from either public Python actor file share that union,
without duplicating subjects. Aggregate and unknown consumers retain the complete
project inventory and controls. An unknown requested project refuses. The
independent selector unit gate covers every leaf route, aggregate fallback,
deduplication, inventory order and unknown subjects; runtime banking does not
replay unrelated project actors just to measure a newly added leaf.