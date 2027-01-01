# 0080. The case record

- **Status:** Accepted
- **Date:** 2026-11-08
- **Implementation:** 🟡 Partially implemented — the record's builder, its check and the collection writing it; the
  pins and the generated tutorials follow
- **Priority:** High
- **Forward constraint (binding on new features):** a tutorial, docs page or collection entry learns a case's files,
  start, pinned values and tutorials from its record, built by `tools/checks/case_records.py`; nothing keeps its own
  list of cases or copies a value the record holds.

Extends [One example catalogue](0048-one-example-catalogue.md) and
[Online sources and the collection index](0068-online-sources-and-collection-index.md).

## Context

The owner asked for one case, one example and one tutorial per interface, kept in step (2026-11-07): each case of the
collection has an example project with one start that is not yet fitted, a Python notebook, a built-in tutorial in the
app, a docs page for the app and a docs page for the command line, and the example fits to the same values from the
command line, Python and the app. ADR-0048 already made one registry (`docs/user/cli/projects.yml`) and one project
per case, with the tutorial file named by the case id. What is missing is one place that says, for each case, which
files a tutorial teaches from, which values a fit must reach, and which tutorials exist, so that the generated
artefacts read it instead of restating it, and a check can refuse a case that lacks any of them.

## Decision

1. **The cases.** A case is a registry row with `user-facing: true`, as ADR-0048 has it. There are 23, 21 fitted and two
   simulations: ADR-0048's catalogue without the Si time-of-flight and NaCl X-ray simulations, which are removed with
   their projects, tutorials and collection entries, and with a single-crystal simulation of the Tb₂Ti₂O₇ HEIDI case,
   its structure and instrument without measured data, so the simulations are one powder (`pd-neut-cwl_lbco_simulation`)
   and one single crystal. `pd-neut-cwl_yap-spodi_3k` and
   `pd-neut-cwl_yalo3-al2o3-spodi` hold the same measurement, so they are one case, `pd-neut-cwl_yalo3-al2o3-spodi`,
   matched to diffraction-lib's `refine-yap-3k`; the other is not a case and has no tutorial. The scan case is
   `pd-neut-cwl_cosio-d20_scan-213f`; `pd-neut-cwl_cosio-d20_scan` stays a fixture and leaves the collection.
   Since 2026-12-24 there are 29: ADR-0048 has the latest change of the list.
2. **What is written, and where.** A record is built, never written by hand, from what the repository already holds:

   | field | from |
   |---|---|
   | `id`, `order` | the registry row and its place among the cases |
   | `title`, `nav_title` | two titles (the owner, 2026-11-08): the page title, the row's `title:`, `<sample> on <instrument>` (`Co₂SiO₄ on D20`), as the breadcrumb section already names the technique; and the one-line navigation title, `<short sample name> <code>` from the row's `short-name:` and the case id's technique code (`Co₂SiO₄ pd-neut-cwl`, `YAlO₃+Al₂O₃ pd-neut-cwl`). The docs' navigation, the tutorial pages and the app's Tutorials list use them; the check refuses a case without both, or two cases of one section with one navigation title |
| `diffraction_lib` | the row's `diffraction-lib: <tutorial>` (diffraction-lib has this case, `match: same`) or `follows-diffraction-lib: <tutorial>` (a case without one takes that tutorial's outline, `match: follows`) |
   | `structures`, `experiments` | the project's `structures/*.edi` and `experiments/*.edi`, as the collection's entry ids `<id>-<stem>` |
   | `data` | the measured pattern of each of the project's experiments that holds one, which `build_collection.py populate` exports as a plain `x y sy` file, as the collection's entry ids `<id>-<experiment>-data`; a tutorial loads its data from there |
   | `tags` | the case's tags as the app's Examples list shows them, in its order: each a facet, value and label (`{facet, value, label}`), the facets and labels from `app/examples/tags.json` and the values the catalogue derives from the case's project (`app/examples/metadata.json`, `tools/dev/example_metadata.py`). The dimensionality and the polarisation, which have one value each, are left out. The record is their one source: the app's Examples list and Tutorials dialog, the docs tutorial and examples pages and each notebook's header show exactly these, with the same names, colours and icons, and a check compares every surface with the record (the owner, 2026-11-08) |
| `section`, `section_icon` | the tutorial section every interface groups the case under, and its Font Awesome icon, in this order (the owner, 2026-11-08): Getting started (`rocket`, the case whose structure is built by hand), Simulation (`calculator`), Multiple datasets (`layer-group`, a joint or scan fit), Single crystal (`cube`), else Powder (`chart-area`); the first rule that holds decides, from the record's own `structure_from` and `tags`. The overview pages, the navigation, the app's lists and the notebooks show these names and icons |
| `structure_from`, `data_from` | the row's `structure-by-hand: true` (the structure is built step by step: `hand`; else loaded from the collection's CIF: `collection`) and `data-from-file: true` (the data also come from a file on the user's disk: `[collection, file]`; else `[collection]`), the same on every interface (the owner, 2026-11-08; the command line cannot build a structure yet, so its page loads the starting project there) |
| `provenance` | the complete authored `PROVENANCE.md` text, including data-source and estimated-uncertainty disclosures; missing or empty provenance refuses the record check. Portable collection records retain that text unchanged |
| `pin` | the `regression-pin` quantities of the case's `expected.json`, with its `source.pins` block: the edi commit the values came from and the reason they were last changed |
   | `tutorials` | by the case id: `docs/user/tutorials/<id>.ipynb`, the app's built-in tutorial `<id>`, `website/surfaces/docs/application/tutorials/cases/<id>.md`, `docs/user/cli/<id>/index.md` |

   The pins are regression pins: they show that the three interfaces and later versions agree, not that the values
   are right. Correctness stays with the FullProf references in the same `expected.json` (ADR-0048 §10).
3. **One builder, one check.** `tools/checks/case_records.py` builds every record and refuses a case without one of
   its fields or artefacts, naming the case and what is missing. `tools/checks/example_catalogue.py` runs it, so the
   `cli-projects` task fails on a partial case. An artefact a later step of the work adds (the built-in tutorials,
   the app pages) joins the check in the change that adds it.
4. **The collection carries the record.** `tools/data/build_collection.py index` writes each case's record into its
   project entry as `case`, schema `edi-case/1`. ADR-0068's readers ignore fields they do not know, so an installed
   app keeps reading the index. The notebooks, the app's tutorials and the docs pages are generated from the records
   where they can be. A tutorial loads its case's structure and data from the collection by the record's ids,
   never from a file downloaded by hand (the owner, 2026-11-08); a case whose tutorial loads a CIF has that CIF published
   as its structure entry.

### Lesson records point to case records (amendment, 2026-12-01)

A lesson record ([ADR-0119](0119-lesson-records.md)) references the case records its inputs and pins come from and
never copies them: the record names the case id and the files it uses, and a result check names the case value it
expects.

### Values of another program for a former model (amendment, 2027-01-01)

A value another program fitted is never replaced by a pin of edi's own fit. When an example gets another model or
another pattern, `quantities` holds edi's pins for the present project, and the values that belong to the former one move
to a `references` block of the same `expected.json`, unchanged in value, kind and limit. The block names the program
(`engine`), its output (`artifact`), the fixed copy of the former example (`project`) and what changed (`difference`).
`tools/checks/cli_projects.py` fits that copy and compares it with these values, beside the fit of the present project. It
refuses a block that lacks one of these fields, or whose values differ from the record of the fixed copy. A value the
present model still has to meet stays in `quantities`. The case's `PROVENANCE.md` names the difference and its reason.

### Fixed projects for development tests

Development tests use the project and expected result in the fixture manifest under
`tests/fixtures/projects`. Existing CLI-only cases keep their original inputs. A test that fits
or saves works on a disposable copy. The app catalogue, lessons and CLI documentation checks
read the current example files. The nightly catalogue gate opens each current project, checks
convergence and repeat fit stability, and checks physical results, the declared fit-quality
limit and any independent publication comparisons. Simulation examples calculate their
patterns without measured observations.


An example with an authored fitted project keeps its fit-quality limit and endpoint values in
`live-quality.json` beside its start. `tests/fixtures/projects/record_live_quality.py` records
the values and the source result's digest from the saved fitted project. Other examples use their
own declared limits and regression records. A publication comparison names the publication,
quantity and standard uncertainty separately. The live gate checks it within three combined
standard uncertainties. A declared comparison fails when its result or required uncertainty is missing. A repeat fit can move a value by up to
0.1 of its standard uncertainty and change chi-square by at most the fit’s own relative tolerance (default 0.0001).

## Consequences

- A case cannot be added, renamed or dropped in one place only: the registry, the project, `expected.json` and the four
  tutorials are checked together.
- The collection says, for each example, which structure and data files teach it and which values it reaches.
- `pd-neut-cwl_yap-spodi_3k` needs a page, provenance, notebook and catalogue entry as every case has.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| A hand-written `case.json` per case | Rejected: it would restate the registry, the project and `expected.json`, and drift from them |
| A new `case` kind in `index.json` | Rejected: ADR-0068's reader refuses an unknown kind, so every installed app would stop reading the index |
| A separate pin file | Rejected: `expected.json` already holds the CLI's regression pins; the case pins extend it |

### Catalogue addition coverage

The later TbTi simulation and CoSiO HEiDi additions participate in the source-text
and displayed-field app witnesses alongside the retained cases. Their source-only
generators add input expectations without refreshing earlier measured or calculated
values. The registry and app metadata preserve the independent current inventory
order: simulations first, then powder fits/scans and the declared single-crystal
cases. Source-hash transitions for the two CoSiO powder cases admit only the
previously approved ADP free flags and removal of the retired stop-rule field;
all prior experimental and displayed-value expectations remain exact.


Application and Command line page renderers retain the authored Python tutorial's
opening context before their interface instructions. This carries data limitations
and uncertainty estimates into each published interface, rather than discarding them
when writing stage screenshots or file-edit instructions. Existing numerical output
blocks are retained when adding that context to committed pages.


Presentation observers distinguish the notebook's markdown H1 from installation
code comments. Titles use the declared sample/instrument form and identify cases
within their sections. SVG badge observers compare both visible and accessible
labels, coloured backgrounds and the exact shared font icon's nested view box and
path digest. External symbols, extra paths, altered glyphs and changed badge counts
refuse, just as they do for inline symbol markup.


Historical seed inventories retain their original complete blob identities across
the already committed release regression retake. A source-only archive binds
whole before/after documents and preserves every independent physical reference
and tolerance. Its one explicitly source-described engine-iteration retag is
narrowly validated; it cannot authorize changing another reference or file.
The later CoSiO2K changed-input epoch is outside this projection. These witnesses
prove archived source retention and make no new fit correctness claim. The seed
stop-rule witness reads its complete live source epoch before the older byte
projection, so it does not demand a later field in a pre-field archived document.


Existing cases whose pin metadata was omitted gain an archival document identity:
`source.pins.kind` is `committed-document`, `commit` names the Edi commit containing
the identical prior expected document, and `record_sha256` binds that document.
The reason identifies its published source and points to the unchanged authored
provenance for the calculation conditions. No fit is rerun or original engine
binary identity inferred. The source-only before/after archive and mutation
controls retain every reference, tolerance, regression value and original byte.
Simulation records read their existing `calc.quantities`; fitted records keep
root quantities. Missing provenance continues to refuse future partial records.


The measured-data field and collection producer also cover embedded single-crystal
observations. Existing supplied reflection files are copied byte for byte; other
measured `_refln` tables export their original h, k, l, intensity and uncertainty
tokens to a CIF reflection asset, omitting calculated columns. Powder x/y/s.u.
export retains its existing spelling. Both geometries use the same asset-id and
sidecar writer. A data-free simulation exports no measurement asset. Malformed
row cardinality refuses instead of manufacturing observations.


Saved-byte witnesses also retain the retired cylinder `abscor2` scalar only as
an in-memory fixed-zero projection. The input must declare exactly one fixed
zero (or equal its complete archived removal source); the current output must
omit that scalar and retain cylinder absorption with its active coefficient.
The projected document still has to recover the original whole-file hash.
Nonzero, free, duplicated or unexpectedly emitted retired scalars refuse, and
changes to active coefficients remain visible to the unchanged hash witness.
No reference, tolerance, regression hash or actual saved output is rewritten.


The retained screenshot inventory follows the original single-crystal rename
record, rather than expanding when source-only catalogue witnesses are added.
New cases still run their real input/display checks; new rendered image pins
require an actual capture with provenance. Existing image subjects and bytes
remain required. Structure-chip observers use the owner-declared full labels
“Crystal structure” and “Magnetic structure”, and include the added magnetic
CoSiO HEIDI case in their independent membership set.


The production case check refuses missing pin provenance as well as missing
source disclosures: each record must carry a complete commit identity, a
nonempty reason and its declared regression values. The collection cannot
silently publish a future partial case after the current annotations are added.


Catalogue source identifiers use forward slashes on every host. Native Windows
filesystem paths remain native while reading; serialization uses POSIX relative
identifiers, so Windows regenerates the same metadata and collection references
as Linux and macOS. Cross-platform controls exercise the real description builder
with both path representations and compare every field to committed metadata.


The native-written browser qualifier authenticates annotated expected documents
through the same exact insertion-only provenance archive before checking its
unchanged original reference hash. Its producer receipt still records the actual
current file hash. Added documentary provenance cannot change quantities,
tolerances or disclosures, nor conceal a changed or re-signed reference document.


Overview observers validate the shared decorative glyph separately from the exact tag
label and accessible text. The private-use font character must not become part of
the label comparison. Both older qualified icon paths and current shared icon names
retain the declared icon identity in navigation; the icon basename stays exact.
The native catalogue snapshot is refreshed through the documented import command,
including the existing single-crystal cases and full Crystal structure / Magnetic
structure labels. Its receipt names the actual source commit and file hashes;
no numerical or screenshot references are regenerated.

## Tutorial test execution

The lightweight source, chapter, parser and damaged-input controls run in the PR groups. Real CLI lessons execute
several numerical fits, and native recipe journeys construct the GUI project and execute its fit stages; these full
workflows run in the declared nightly system group with their existing predicates, cases and completion guards.
Neither their expected numerical pins nor tier thresholds change with that scheduling choice.

Navigation reuses the on-demand host protocol already used for shared controls (ADR-0076). One module owns one real
Main window and waits for its ordinary Home intro once. Each requested Qt row still waits for its own Python permit,
executes its own input and assertions, and reports its own native result. Adjacent callout geometry rows retain the
actual forward interface walk instead of opening the project and replaying every earlier step again. Missing earlier
requested rows are traversed by genuine Next input. Other cases close their project and original popups between rows.
Native and Python lifecycle costs stay recorded as module setup; each row's action cost remains separately measured.

The source observer restores borrowed model ADP representations after observing a lesson. Independent initial
parameter eligibility is prepared once per module; selecting an already selected representation does not rebuild it.
A real representation change still rebuilds the offered parameter population before its next stage is observed.


Recipe observations keep a separate native process for each complete scientific journey. Independent clock,
fit-grammar, original menu and model controls run first. A blocked native action cannot hide the other declared
recipes: each records its own actual exit, last step and raw log. The existing overall 7,200-second guard remains;
a stalled-action guard is the sum of the walker's existing input, polish, advance, idle, incubation and target guards,
plus only the current step's explicitly reported fit-work allowance. Diagnostic activity cannot restart that guard,
a later step retires an earlier fit allowance, and partial log writes wait for a complete line. This guard shortens
the failure path; it does not raise a tier bound or change a scientific assertion. The From file witness observes
the original open Load menu before measured data exists, as well as its genuine Escape closure.

The staged CLI lesson retains every final scientific outcome pin at its original tolerance. Its final fit starts from earlier fitted values, so its work count is checked against its own complete iteration trace rather than the one-shot starting-project iteration pin. The original one-shot CLI pin gate still checks that exact work count. A paired unchanged-assertion replay on LBCO demonstrated five iterations for the saved starting project and one for the staged final fit, with both reduced chi squares exactly 1.29684855.

The strategy label observer shares an independently loaded population once per module. Its named-member rule distinguishes a proper subset of the actual offered category from the entire category; Free All is required for a large whole category, while Free All would change the scientific choice of a partial subset. Datablock selectors and explanatory sentences are not parameter lists. Selector lists retain exact named-block admission, including comma-separated lists; an empty selector is refused. Explicit parameter expressions may contain literal model row keys without turning those keys into reflected attribute names.

Scan input attestation follows the actual adjacent download, original ZIP owner and extraction into the same project's declared sequential-fit directory. Its asset inventory includes the independently declared scan archive. Starting and resuming each count as the actual Python scan calls; Stop starts no fit. A resume must retain the exact template and relations. Element-named coordinate prose selects the actual model's matching sites. Whole notebook filesystem/checker workflows retain their original assertion bodies at PR integration cadence, leaving pure parser controls in unit tier.

The shipped quality check uses the precision written in the description, and only compares a reference for the same fit
route and quantity. A template's FullProf factors apply to that template. A simulation compares only calculation
quantities. Unmatched quantities are reported as `no reference`.

Two observations need an app result. Powder reflections need the effective Gaussian and Lorentzian widths used by the
calculation, including phase, direction, tables and corrections. The Python scan-completion callback needs the point's
unrounded result, its bank objectives and the fitted model with measured data and flags, so a test can repeat it once.
The gate checks the returned model and fit and compares matching authored point quantities with the published rows.
Unrounded point and bank objectives, complete per-point physics, repeats from fitted points, effective widths and
unmapped background angles remain unavailable. FullProf IRF has no free flags, so the ceria instrument-file
requirement needs a recorded flag-bearing representation.
