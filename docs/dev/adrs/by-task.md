# ADRs by task

This page finds an ADR. The rule is in the ADR.

"Read when" is a guide and binds nothing. "Rule" is copied from the ADR; it may be only the first
sentence, and "..." marks a text that goes on. An ADR with a second theme is listed under both.
`python3 tools/checks/adrs.py --write` makes this page from `adrs.tsv` and the ADRs.

## Boundaries and architecture

- **[0001](0001-product-scope-and-relation-to-crysta.md) Product scope & relation to crysta (edi owns the user-facing API)** (Accepted; built: yes)
    - Read when you decide whether a type, a file format or a calculation belongs in edi or in the engine
    - Rule: edi is the product repo and the single home of all user-facing API types.
- **[0002](0002-monorepo-layout.md) Monorepo layout `lib/ app/ cli/ docs/`** (Accepted; built: partly)
    - Read when you add a top-level folder, or choose between core, lib, app and cli for new code
    - Rule: Keep the surface split. Product logic is implemented once in `core` (ADR-0009); the Python API surface lives in `lib` and is Qt-free; `app`/`cli` consume the core and never redefine product types. A new surface is a new top-level directory, not code smeared across existing ones.
- **[0003](0003-crysta-engine-boundary.md) crysta engine boundary (public API only)** (Accepted; built: partly)
    - Read when you call the engine in a new way, or need something its public API does not offer
    - Rule: edi calls crysta's public API only — no reaching into engine internals. Progress/cancel callbacks, the residual-only refinement API, and the undo/EditCommand primitive come from crysta; a new refinement or calculation flow binds through that public API, not a private symbol or a copied internal.
- **[0009](0009-cpp-product-core-thin-bindings.md) One C++ product core; thin bindings and hosts** (Accepted; built: partly)
    - Read when you write product logic and must choose between the core and a binding, a page or a command
    - Rule: Product logic — the user-facing model, `.edi`/ CIF I/O orchestration, analysis configuration, session/undo logic — is implemented once, in the C++ product core (`core/`). The Python library, the QML app, and the CLI are thin, logic-free consumers (bindings / hosts / presentation). ...
- **[0013](0013-weak-reference-policy.md) Production weak references are prohibited; the flag is test instrumentation** (Accepted; built: not stated)
    - Read when you want to use a weak reference, or bind a class that Python can refer to weakly
    - Rule: Production weak references are prohibited in edi (and, as the shared policy, in crysta): production ownership is `shared_ptr` + `keep_alive`.
- **[0014](0014-xray-scattering-source-selectors.md) The X-ray scattering-source selectors: edi carries crysta's category as written** (Accepted; built: not stated)
    - Read when you add or change the X-ray form factor or dispersion source of an experiment
    - Rule: The category. On an experiment whose `_experiment_type.radiation_probe` is `xray`, edi reads and writes `_scattering_source.xray_form_factor` (`wk1995`, `it1992`) and `_scattering_source.xray_dispersion` (`cromer-liberman`, `sasaki1989`, `it1992`, `none`) exactly as crysta defines them.
- **[0017-tokens](0017-tokens-cross-through-crysta.md) Tokens cross into crysta through crysta's own converter** (Accepted; built: yes)
    - Read when you pass a selector value or type name from a file to the engine, or add a new one
    - Rule: a new token field crosses the adapter only through crysta's converter. edi holds and shows the file's spelling and builds no crysta model token itself; it keeps no list of a crysta vocabulary and no mapping between its two spellings.

## Files and formats

- **[0010](0010-parameter-metadata-and-vocabulary.md) One parameter vocabulary, with metadata on the parameter** (Accepted; built: yes)
    - Read when you add or rename a parameter, or change its unit, limits, display or tags
    - Rule: every public parameter name appears once across edi's surfaces — Python attribute, identity path, `.edi` item and crysta seam label agree leaf-for-leaf — and every `Parameter` a model carries points at a committed `ParameterSpec` declaring `units`, `validator`, `display` and `tags`. ...
- **[0012](0012-collection-protocol.md) The R15 collection protocol: live keyed views over shared-item storage** (Accepted; built: not stated)
    - Read when you add a collection to the Python package, or change how its items are added, removed, looked up or kept alive
    - Rule: Item storage is shared, copies are deep.
- **[0016](0016-collection-owned-loop-ids.md) Collection-owned loop ids: every loop category's ids are unique by construction** (Accepted; built: yes)
    - Read when you add a loop with ids, rename or duplicate a row, or name a file after an id
    - Rule: A new loop category declares its identity column in the loader's identity table. - If a category's ids are stored, its items carry an `ItemKey` inside an `ItemVec`. ...
- **[0018](0018-one-column-table-for-every-category.md) One column table for every category** (Accepted; built: yes)
    - Read when you add a category, a loop, a column or a cell type to the project model
    - Rule: A new category gets one schema in `core/include/edi/model.hpp`, and `tools/checks/category_census.py` must find it. A loop of items is an `ItemVec<Row>` whose row type has a `crysta::RowSchema<Row>`. - A cell of a loop row is a cell view: `ItemKey`, `detail::Written<T>`, `detail::WrittenText` or `Parameter`. ...
- **[0029-listview](0029-listview-tables.md) ListView tables** (Accepted; built: not stated)
    - Read when you add or change a table in the app: its rows, cells, columns or widths
    - Rule: Use those ListView types for every edi table, including dialogs and project lists.
- **[0044](0044-pattern-charts-and-excluded-regions.md) Pattern charts and excluded regions** (Accepted; built: yes)
    - Read when you change the pattern charts, their axes and areas, or how excluded regions are stored and drawn
    - Rule: Excluded rows carry no derived values.
- **[0054](0054-experiment-description.md) Each experiment describes itself** (Accepted; built: yes)
    - Read when you add or change what an experiment says of its sample, dimensionality, polarisation, instrument or facility
    - Rule: The model. `ExperimentType` holds `dimensionality` and `polarisation`, the instrument its `name` and `facility`, each as declared and empty until declared.
- **[0134](0134-experiments-hold-datasets.md) Experiments hold datasets** (Accepted; built: not stated)
    - Read when you change how experiment files hold datasets or detector banks, or how experiments are grouped
    - Rule: an experiment is its file `experiments/<experiment>.edi`. Each block is a dataset or one of its detector banks. The file itself holds the dataset membership.
- **[0144](0144-neutral-number-and-date-formats.md) Numbers and dates without the user's language** (Accepted; built: yes)
    - Read when you format, read or compare numbers, dates or keywords in C++, or add a program that uses Qt
    - Rule: a program that makes a Qt application object calls `edi_app::use_neutral_formats()` right after it, fixed words are compared with `edi/ascii_text.hpp`, and code in `core` and `lib` reads and writes numbers and dates without the C library's locale.
- **[0145](0145-pattern-columns-and-csv.md) Pattern columns in .edi files and patterns as CSV** (Accepted; built: yes)
    - Read when you add a calculated column to a pattern, or change the pattern CSV export
    - Rule: a new calculated column of a pattern gets one name, `_data.<name>` in the experiment file and `<name>` in the CSV, and the CSV is written by `core/src/pattern_export.cpp` alone.
- **[0150](0150-the-project-record-keeps-the-experiments-order.md) The project record keeps the experiments' order** (Accepted; built: yes)
    - Read when you read, write or change the order of the experiments in a project
    - Rule: a reader of a project folder orders its experiments by the project record, never by the file names; a new way to add, remove or arrange experiments changes the order the record writes and nothing else.

## Project, saving and undo

- **[0031-application](0031-application-settings-and-per-page-settings.md) Application settings and per-page settings** (Accepted; built: partly)
    - Read when you add a preference or setting and must choose between the app's own store and the project file
    - Rule: a setting about how the app looks or behaves on this machine goes in the app-settings store, never in a project's `.edi` files; a setting that changes what a project calculates or fits goes in the project.
- **[0034](0034-fit-correlations-computed-once-and-shared.md) Fit correlations computed once per fit and shared** (Accepted; built: yes)
    - Read when you add a result per scan file, an Undo step that takes back fit results, or change how fit correlations are calculated, kept or saved
    - Rule: a per-file fit result (correlations today, per-phase R factors next) is made once, from that file's fit, and kept as an immutable shared object. Nothing rebuilds a scan's results from the start, copies them for an undo step or names them pair by pair in memory.
- **[0039](0039-project-output.md) Project output** (Accepted; built: yes)
    - Read when you write, rename, append to or remove any file under a project folder
    - Rule: a new writer of anything under a project folder, in the core, the app or the Python library, calls the engine's `crysta/project_output.hpp` or `edi._project_output`; it never opens, appends, renames or removes a project file with the filesystem's own calls, and a source scan refuses one that does.
- **[0052](0052-project-folders-archives-and-opening.md) Project folders, archives and opening** (Accepted; built: partly)
    - Read when you open, save, export, unpack or recover a project, or add another project archive or saving route
    - Rule: a project is one folder; every surface reads and writes a project archive through the core's `project_archive` functions and saves through `adopt_saved_project` after the write, so no surface gets a second archive format or a save the others cannot reopen identically.
- **[0055](0055-assistant-controller-and-tools.md) Assistant controller and tools** (Implemented; built: yes)
    - Read when you add an assistant tool, let the assistant edit, fit, undo or save, or save, copy or export a project while it works
    - Rule: no rule line
- **[0069](0069-linked-data.md) Linked measured data** (Accepted; built: partly)
    - Read when you copy or link measured data, change checksums or missing-file handling, or change how a save is published
    - Rule: Load measured data From files…, From a folder…, From EasyDiffraction database… and From web address… take several files.
- **[0100](0100-untitled-operation.md) Naming and first saving of untitled work as one operation** (Accepted; built: yes)
    - Read when you change how new work gets its name and folder, or its first save
    - Rule: One operation per request. `UntitledOperation` (`app/src/untitled_operation.{hpp,cpp}`) holds an `id`, unique within the session; its owner (the untitled project and its replacement generation); its origin (manual Create, Save, guard Save for Close, Quit, Replace or Open, or the assistant's Create); the dialog's form; its destination; and its state.
- **[0137](0137-in-place-project-writes.md) In-place project writes** (Accepted; built: yes)
    - Read when you write several files of an existing project together, or read a project that another program may be changing
    - Rule: a command that replaces files of an existing project writes them as one set through `replace_files` (Python: `edi._project_output.write_project_files`), and any other writer of a project folder (a save, a publication, an append) holds the project's lock for its whole change. ...
- **[0149](0149-undo-and-redo.md) Undo and redo: one history in the core** (Accepted; built: partly)
    - Read when you add an edit, a saved category or an action that Undo must take back
    - Rule: a new `Edit` factory names the parts of the project it may change (its footprint), a new saved category joins a section of the history, and no page records an undo step of its own.
- **[0150](0150-the-project-record-keeps-the-experiments-order.md) The project record keeps the experiments' order** (Accepted; built: yes)
    - Read when you read, write or change the order of the experiments in a project
    - Rule: a reader of a project folder orders its experiments by the project record, never by the file names; a new way to add, remove or arrange experiments changes the order the record writes and nothing else.

## Projects and files of other programs

- **[0096](0096-fullprof-project-import.md) Import and export FullProf projects** (Accepted; built: partly)
    - Read when you change the import or export of FullProf projects, or add a FullProf model
    - Rule: Load project > Import FullProf... reads a PCR file through the shared import base (ADR-0098), which also names the project after the PCR file and checks its parameter metadata.
- **[0097](0097-gsas-ii-project-import.md) Import GSAS-II projects** (Accepted; built: partly)
    - Read when you change the import of GSAS-II projects, or add a GSAS-II model
    - Rule: The core owns both GPX decoding and model translation. An additional GSAS-II model must declare its admission rules, source units and independent numerical reference.
- **[0098](0098-project-import-from-other-programs.md) Import projects from other programs** (Accepted; built: yes)
    - Read when you add or change the import or export of any other program's projects
    - Rule: A new program joins by adding one importer to the base. The session, the GUI and the loader never test for one program's files, and crysta gets no option that exists only to match one program.
- **[0099](0099-cryspy-project-import.md) Import and export cryspy projects** (Accepted; built: partly)
    - Read when you change the import or export of cryspy projects
    - Rule: Reading. The core reads the rcif text itself: data blocks, items, loops, quoted values and text fields.
- **[0114](0114-le-bail-and-pawley.md) Le Bail and Pawley fits** (Accepted; built: partly)
    - Read when you change Le Bail or Pawley fits, or the choice of calculation method for a structure
    - Rule: which calculation methods a structure may take, the switch and what a fit can free under each come from crysta (`calc_method_options`, `set_calc_method`, the fit marks of ADR-0053), reached through one core function each; no surface lists methods or keeps its own rule. A project whose structures are all Rietveld opens, fits and saves as before.
- **[0138](0138-magnetic-reflections-group.md) Magnetic reflections group** (Accepted; built: yes)
    - Read when you change which magnetic reflections of a powder pattern are listed, or their d-spacing limit
    - Rule: A group of its own on Extra, "Magnetic reflections", last in the tab, shown only while the experiment links a structure with magnetic moments to a powder pattern; a single crystal lists its measured reflections, so it takes no limit and shows no group.
- **[0142](0142-projects-from-gsas-maud-topas-jana.md) Projects from GSAS, MAUD, TOPAS and Jana2020** (Accepted; built: partly)
    - Read when you change the import of GSAS, MAUD, TOPAS or Jana2020 projects
    - Rule: each importer goes through ADR-0098's shared steps and reads what edi already reads with the reader that reads it: instrument records with the instrument file readers (ADR-0129), data files with the measured-data readers (ADR-0136, ADR-0141). What edi cannot hold is refused by name, never dropped.
- **[0146](0146-project-exports-to-other-programs.md) Project exports to other programs** (Accepted; built: partly)
    - Read when you add or change an export of a project to another program
    - Rule: One list. ADR-0098's `project_exporters()` lists every program, in the order cryspy, FullProf, GSAS-II, MAUD, Jana2020, TOPAS.

## Measured data and downloads

- **[0068](0068-online-sources-and-collection-index.md) Online sources and the collection index** (Accepted; built: partly)
    - Read when you change online loading, the sources table, or the index of a data collection
    - Rule: One Load menu per page. The Structure and Experiment pages each show one row of three buttons: Load ▾, Create, Duplicate.
- **[0069](0069-linked-data.md) Linked measured data** (Accepted; built: partly)
    - Read when you copy or link measured data, change checksums or missing-file handling, or change how a save is published
    - Rule: Load measured data From files…, From a folder…, From EasyDiffraction database… and From web address… take several files.
- **[0075](0075-one-collection-download-implementation.md) One collection download implementation** (Accepted; built: yes)
    - Read when you download from the example collection, or give a new interface access to it
    - Rule: a new interface or feature that reads EasyDiffraction's collection supplies only a transport and its presentation; choosing the location, falling back, resolving an id or a listing number, checking size and digest, choosing where a file goes and unpacking an archive happen once, in the core.
- **[0126](0126-loading-measured-data-essential-values-and-automatic-options.md) Loading measured data: essential values and automatic options** (Accepted; built: yes)
    - Read when you add a route that loads measured data, or something to ask, estimate or set automatically at loading
    - Rule: a new way to load measured data, or a new value a file can carry, goes through this ADR's one popup and one list of essential values: the popup is shown after the route's reads (ADR-0110) and before its apply, a value the file supplies is never asked, and every automatic step applies inside the load's one undo step through `edi::apply_load_options`, never beside it.
- **[0130](0130-copy-or-link-online-data.md) Copy or link online data** (Accepted; built: partly)
    - Read when you link or copy data from the web, or change its cache, checksum or offline use
    - Rule: data a project reads from the web is linked by one source and one content identity on `_data_source`, and no byte of it reaches a reader, a fit or a save before it passes its check against that identity; every interface reads it through `edi::online` and the one shared cache, supplying only its transport.
- **[0136](0136-gsas-measured-data-files.md) GSAS measured data files** (Accepted; built: yes)
    - Read when you read a GSAS measured data file, or change how pattern files are recognised
    - Rule: a reader of patterns asks `is_gsas_data_file` before it reads plain columns. A layout whose x or normalisation the file does not decide is refused.
- **[0141](0141-bruker-measured-data-files.md) Measured data files of diffractometers** (Accepted; built: yes)
    - Read when you add or change a reader of a diffractometer maker's raw or dat files
    - Rule: a reader of `.raw` and `.dat` files goes by what the file holds, never by the name. A file whose x, intensity or counting cannot be decided is refused, naming its maker and format. A new maker's reader joins `instrument_data_maker` and this ADR.

## Structures, symmetry and scattering tables

- **[0022](0022-structure-scene.md) The structure scene: one description every structure renderer draws** (Accepted; built: partly)
    - Read when you add atoms, bonds, polyhedra, labels or a style to the structure view, or write a new structure renderer
    - Rule: a structure renderer draws only what `edi::present_structure` and `edi::scene_drawing` return and the values of `edi::structure_style_table()`. It computes no position, bond or distance, chooses no element colour or radius and keeps no atom, bond or cell data of its own. A new primitive, option or style is added to the description, never to one renderer.
- **[0025](0025-several-structures-and-linked-structures.md) Several structures and linked structures** (Proposed; built: partly)
    - Read when you add a quantity that belongs to one phase, or code that assumes one structure per project
    - Rule: a project with one structure looks, loads, saves and fits as before. A quantity that belongs to one phase lives on the experiment's linked-structure row or on a row keyed by `structure_id`. ...
- **[0027](0027-anisotropic-displacement-parameters.md) Anisotropic displacement parameters** (Accepted; built: yes)
    - Read when you change atomic displacement parameters: their types, conversion, symmetry ties or display
    - Rule: a site's displacement stays in the type its file or its user declared, and every conversion between types is crysta's. edi computes no conversion, no site-symmetry tie and no equivalent value of its own.
- **[0151](0151-atom-type-dialog.md) The Atom type dialog** (Accepted; built: yes)
    - Read when you change how a site's atom type is chosen, or show isotopes and their abundances or scattering values
    - Rule: a site's atom type is chosen in this one dialog, which offers only the types every linked experiment computes with; scattering values come from the table the structure reads, never from the file of abundances.

## Magnetism

- **[0078](0078-magnetic-structures.md) Magnetic structures in edi** (Accepted; built: partly)
    - Read when you change magnetic structures: moments, form factors, their files, tables or arrows
    - Rule: Core ownership. A structure holds its moments as a keyed loop of rows (`atom_site_moment`, one per magnetic site, three parameters each), its form factors as another (`magnetic_form_factor`, one per declared type, three coefficients each) and the rest of the magnetic description as one value, held as written. crysta reads, checks, calculates and writes all of it: the ties a site's symmetry imposes on its moment, the moments in the cell and the magnetic intensity come from crysta through the adapter, never from edi code.
- **[0122](0122-magnetic-analysis-from-the-command-line.md) Magnetic analysis from Python and the command line** (Proposed; built: not stated)
    - Read when you change magnetic symmetry analysis in Python or on the command line: peaks, propagation vectors, groups
    - Rule: Python and `python -m edi magnetic` use the core operations the app calls.
- **[0138](0138-magnetic-reflections-group.md) Magnetic reflections group** (Accepted; built: yes)
    - Read when you change which magnetic reflections of a powder pattern are listed, or their d-spacing limit
    - Rule: A group of its own on Extra, "Magnetic reflections", last in the tab, shown only while the experiment links a structure with magnetic moments to a powder pattern; a single crystal lists its measured reflections, so it takes no limit and shows no group.

## Profiles and instruments

- **[0040](0040-automatic-background-estimation.md) Automatic background estimation** (Accepted; built: yes)
    - Read when you change automatic background estimation, its settings, or editing of estimated background points
    - Rule: The engine estimates; edi reads its own model.
- **[0086](0086-powder-calculation-range-is-its-grid.md) A powder's calculation range is its grid** (Accepted; built: yes)
    - Read when you read, change or show the calculation range of a powder pattern
    - Rule: a powder's calculation range is read from and written to its generated grid in `core/` (`edi::pd_calculation_range`, `edi::set_pd_calculation_range`); no surface keeps its own copy of the bounds.
- **[0129-crystallite](0129-crystallite-size-and-strain-per-phase.md) Crystallite size and strain per phase** (Accepted; built: yes)
    - Read when you change crystallite size or strain: their models, rows, files or controls
    - Rule: Model. An experiment holds a `microstructure` row per linked structure, keyed by `structure_id` like the texture row, a `microstructure_shape` row for each structure whose size model is a crystallite shape, and the `microstructure_size_coefficients` and `microstructure_strain_coefficients` loops keyed by structure and basis label.
- **[0129-instrument](0129-instrument-resolution-and-sample-broadening.md) Instrument resolution and sample broadening** (Accepted; built: yes)
    - Read when you add or change a peak width, an instrument resolution file, or an instrument parameter
    - Rule: a peak width enters an experiment either as instrument resolution or as sample broadening, never as a sum of both. A new instrument format reads into the instrument items, the resolution table and the correction; a new sample model enters through the sample rows. Whether an item is instrument or sample is crysta's dictionary `role`, never a list in edi.
- **[0135](0135-instrument-files-per-bank.md) Instrument files per bank** (Accepted; built: yes)
    - Read when you read an instrument or data file with several detector banks
    - Rule: a file holding several banks or patterns is matched to an experiment's banks by detector angle, through `match_detector_banks`, never by number or order.
- **[0143](0143-peak-width-model.md) Peak width model: combined or separate** (Accepted; built: yes)
    - Read when you change how the instrument's and the sample's peak widths are combined, separated or switched
    - Rule: The item. `_peak_profile.width_model` is `combined` (one set of widths for the instrument and the sample) or `separate` (the instrument resolution plus each phase's microstructure, as in ADR-0129).
- **[0154](0154-surface-roughness-group.md) Surface roughness of a flat specimen** (Accepted; built: partly)
    - Read when you change the surface roughness correction, or you show, save, report or export a fit result, which may be not physical
    - Rule: The items. `_surface_roughness.type` is `none`, `suortti` or `pitschke`.
- **[0171](0171-auto-fit.md) Auto fit** (Accepted; built: yes)
    - Read when you change what Auto fit frees, in which order, what it keeps, holds or gives up, or how it ends
    - Rule: Auto fit decides what the data can decide.

## Fitting

- **[0019](0019-symmetry-ties-in-the-gui.md) Symmetry-tied parameters: disabled on the pages, absent from the Analysis table** (Accepted; built: yes)
    - Read when you show or edit a value that symmetry or a constraint fixes, or add another reason for a value to be dependent
    - Rule: A new kind of dependent parameter (a user constraint, an ADP or occupancy tie) is marked not refinable through the same `CategoryField::refinable` flag, and the pages and the Analysis table follow it without a second rule. - What is refinable is read from crysta's public API, never decided in edi.
- **[0024](0024-parameter-aliases-and-constraints.md) Parameter aliases and constraints: crysta decides, edi keeps the text** (Accepted; built: yes)
    - Read when you add aliases, constraints or another relation between parameters, or convert the project for the engine
    - Rule: edi never parses an expression and never decides whether a parameter is dependent: crysta's public API answers both, and a refusal carries crysta's code. - A new place that converts the model for crysta carries the aliases and constraints with it.
- **[0046](0046-analysis-sidebar-scan-controls-and-filters.md) Analysis sidebar: scan controls and parameter filters** (Accepted; built: yes)
    - Read when you change the Analysis sidebar: scan controls, the parameter filters, or when Fit and the free boxes are enabled
    - Rule: Scan-only controls. The Evolution tab and the Reset and Follow buttons are shown only when the fitting mode is sequential or independent: they act on a scan's datasets one by one.
- **[0049](0049-single-crystal-experiments.md) Single-crystal experiments** (Accepted; built: yes)
    - Read when you change single-crystal experiments: loading, extinction, calculation, fit or display
    - Rule: Model. An experiment whose `_experiment_type.sample_form` is `single crystal` holds `reflections` (h, k, l, the measured F² and its su, a wavelength per reflection for time of flight, and the calculated F² with d and sinθ/λ beside them) and `extinction` (type, mosaic distribution, domain radius, mosaic spread).
- **[0050](0050-observed-reflections-and-fit-cutoff.md) Observed reflections and the fit cutoff** (Accepted; built: yes)
    - Read when you change which reflections count as observed, or the sigma cutoff of a single-crystal fit
    - Rule: Model and file. A single-crystal experiment carries `_reflns.threshold_sigma` and `_reflns.threshold_basis` (`intensity` or `amplitude`), each absent until set; absent, the threshold is I > 2u(I).
- **[0053](0053-what-a-fit-can-free.md) What a fit can free comes from crysta's one rule** (Accepted; built: yes)
    - Read when you offer, refuse or load a free flag, or add a reason why a value cannot be fitted
    - Rule: a surface that offers or refuses a free flag reads the parameter's fit mark (`Parameter::fit_blocker`, `fit_reason`), set by `refresh_fittability` from crysta's rule. No surface keeps its own list of values that cannot be fitted.
- **[0058](0058-assistant-product-skills.md) Versioned assistant product guidance** (Accepted; built: partly)
    - Read when you add or edit a skill or product guidance that the assistant reads
    - Rule: Maintain one editable collection at data/assistant/skills/index.json and <id>/SKILL.md.
- **[0081](0081-independent-fits-per-experiment.md) Independent fits per experiment** (Accepted; built: yes)
    - Read when you change what independent or single fitting does in a project with several experiments
    - Rule: In the `independent` mode, a project without a scan (`_sequential_fit`) fits each experiment alone against the structures it links.
- **[0094](0094-common-phase-scale-factor.md) The common phase-scale factor** (Accepted; built: yes)
    - Read when you change how phase scales are estimated or adjusted when measured data is loaded
    - Rule: When. Measured data loaded into an experiment, or the explicit Estimate action.
- **[0095](0095-single-crystal-reflection-admission.md) Which single-crystal reflections a fit uses** (Accepted; built: partly)
    - Read when you change which single-crystal reflections a fit uses: merging, absences, excluded regions or single reflections
    - Rule: Model and file. A single crystal carries `_reflns.merge` (`none`, `point_group`, `laue_class`) and `_reflns.absences` (`exclude`, `include`), each absent until set (absent: none, include); its `_excluded_region` rows name their axis, `d_spacing` or `sin_theta_over_lambda`; and `_excluded_reflection` lists reflections left out by their indices (with their equivalents under the merge mode).
- **[0114](0114-le-bail-and-pawley.md) Le Bail and Pawley fits** (Accepted; built: partly)
    - Read when you change Le Bail or Pawley fits, or the choice of calculation method for a structure
    - Rule: which calculation methods a structure may take, the switch and what a fit can free under each come from crysta (`calc_method_options`, `set_calc_method`, the fit marks of ADR-0053), reached through one core function each; no surface lists methods or keeps its own rule. A project whose structures are all Rietveld opens, fits and saves as before.
- **[0124](0124-assistant-fitting-sequence-research-and-instructions.md) The assistant's fitting sequence, research and instructions** (Accepted; built: partly)
    - Read when you change the stages of the standard fit, or the instructions every assistant provider receives
    - Rule: a fit the assistant runs for the user goes through `run_fit_sequence`; a new fit kind or experiment type adds its stages to the sequence's table (ADR-0171), never to a skill or to one provider's instructions. Every provider receives the one text in `data/assistant/instructions.md`.
- **[0152](0152-a-finished-fit-is-judged-on-its-values.md) A finished fit is judged on its values** (Accepted; built: yes)
    - Read when you judge, show, save or read a fitted value, its uncertainty or a peak width after a fit
    - Rule: the staged and the plain fit judge a value by one check each, and which parameters a fit varied is read from the list that fit wrote, never derived later.
- **[0171](0171-auto-fit.md) Auto fit** (Accepted; built: yes)
    - Read when you change what Auto fit frees, in which order, what it keeps, holds or gives up, or how it ends
    - Rule: Auto fit decides what the data can decide.
- **[0173](0173-limits-of-a-parameter.md) Limits of a parameter: what may be typed, and what the fit may reach** (Proposed; built: no)
    - Read when you add a fit parameter, change a limit, or change how a fit ends, is shown or is saved
    - Rule: Every parameter that a fit can free has a physical range, which says what a user may type, a fit range, which says what a fit may reach, and a largest step, the most it changes in one step of a fit.

## Scans and joint fits

- **[0026](0026-scan-datasets-and-scale.md) Scan datasets and their scale** (Accepted; built: partly)
    - Read when you change scans of many files: their loading, memory use, scale factor or results files
    - Rule: nothing may keep an object per scan file in memory or read every file up front; a scan's results are stored only in `analysis/results.csv` and, for a series of several experiments, `analysis/results_experiments.csv` ("Two results files" below).
- **[0029-following](0029-following-a-scan-latest-finished-file.md) Following a scan: the latest finished file, when the screen is ready** (Accepted; built: yes)
    - Read when you change how the app follows a running scan or shows its latest fitted pattern
    - Rule: The scan's worker calculates no display frame.
- **[0041](0041-scan-pattern-views.md) Stacked patterns and a 2D map for a sequential fit** (Accepted; built: yes)
    - Read when you change the Stacked or Map tab, or draw many patterns at once
    - Rule: Two tabs. The Analysis page gains *Stacked* and *Map* after *Evolution*, enabled for a scan project and for a joint fit of several experiments (the owner, 2026-10-22).
- **[0087](0087-experiment-sets-and-shared-parameters.md) Experiment sets and parameters shared across experiments** (Accepted; built: partly)
    - Read when you let the user share a parameter or a phase ratio across several experiments
    - Rule: a shared parameter is kept in the `_parametric_fit_shared` loop, not as constraint rows (ADR-0116); rows written earlier still load as ordinary constraints. Sharing phase ratios across patterns writes ordinary alias and constraint rows (ADR-0024), and edi never decides which parameter is dependent.
- **[0088](0088-series-of-joint-fits-and-linked-data.md) A series of joint fits: loading its files and linking its data** (Accepted; built: partly)
    - Read when you load, link or save a series in which several experiments are fitted together at every point
    - Rule: a series is stored as its data folder and one file pattern per experiment; nothing stores, reads or hashes a file per point at selection, open or save.
- **[0089](0089-series-views-shared-and-per-experiment.md) Series views: Evolution by Shared and Per experiment, Map and Stacked by rows** (Accepted; built: yes)
    - Read when you change the Evolution, Map or Stacked views of a series with several experiments
    - Rule: a series view draws from the two results files and from per-pattern summaries built for the rows on screen; it never reads every pattern, never keeps a pattern per point, and never reads a file on the GUI thread.
- **[0116](0116-shared-parameters-and-the-parametric-mode.md) Shared parameters and the joint fit of a scan** (Accepted; built: yes)
    - Read when you change the Shared flag, or how a joint fit treats a parameter across the points of a scan
    - Rule: Two independent flags. A parameter is fixed or free, and per pattern or shared.

## Results and uncertainty

- **[0028](0028-uncertainty-bound-from-fit-conditioning.md) Uncertainty bound from the fit's conditioning** (Accepted; built: yes)
    - Read when you compare a fitted uncertainty between the web and desktop builds, or want to widen that tolerance
    - Rule: Uncertainty parity uses a bound derived from the native fit alone, before any web result exists.
- **[0034](0034-fit-correlations-computed-once-and-shared.md) Fit correlations computed once per fit and shared** (Accepted; built: yes)
    - Read when you add a result per scan file, an Undo step that takes back fit results, or change how fit correlations are calculated, kept or saved
    - Rule: a per-file fit result (correlations today, per-phase R factors next) is made once, from that file's fit, and kept as an immutable shared object. Nothing rebuilds a scan's results from the start, copies them for an undo step or names them pair by pair in memory.
- **[0035](0035-powder-r-factors.md) Powder R factors in the fit result** (Accepted; built: not stated)
    - Read when you add or change an agreement factor, or how a fit result stores or shows it
    - Rule: crysta computes, edi stores. After a fit, edi asks crysta for the factors (`crysta::fit_quality`) of the fitted state and stores them.
- **[0036](0036-the-report-model.md) The report model** (Accepted; built: partly)
    - Read when you add content to the report, its JSON, the HTML writer or a display in Python
    - Rule: every renderer of a report — the HTML writer, `report.js`, the Report page and the Python display — reads a `ReportModel` or its JSON, never the project; only `build_report` reads a project. ...
- **[0045](0045-fit-results-tables-and-agreement-factors.md) Fit results tables and agreement factors** (Accepted; built: yes)
    - Read when you change the fit results dialog, its tables, or how agreement factors are named and ordered
    - Rule: Two tables. The summary table keeps the rows down to the global reduced χ²: the overall status, the fitting time (written `1.3 s`), the iterations and the goodness of fit.
- **[0085](0085-red-su-for-poorly-determined-parameters.md) A red s.u. for a poorly determined or strongly correlated parameter** (Accepted; built: yes)
    - Read when you change when an uncertainty is shown in red, or show uncertainties on a new surface
    - Rule: After a fit, a free parameter's s.u. is shown red for either of two reasons, one colour for both: Poorly determined: |s.u.| > |value|, unless crysta's dictionary marks the item `near_zero`.
- **[0152](0152-a-finished-fit-is-judged-on-its-values.md) A finished fit is judged on its values** (Accepted; built: yes)
    - Read when you judge, show, save or read a fitted value, its uncertainty or a peak width after a fit
    - Rule: the staged and the plain fit judge a value by one check each, and which parameters a fit varied is read from the list that fit wrote, never derived later.
- **[0154](0154-surface-roughness-group.md) Surface roughness of a flat specimen** (Accepted; built: partly)
    - Read when you change the surface roughness correction, or you show, save, report or export a fit result, which may be not physical
    - Rule: The items. `_surface_roughness.type` is `none`, `suortti` or `pitschke`.

## Speed and threads

- **[0020](0020-calculation-worker-and-publication.md) The calculation worker and the publication transaction** (Accepted; built: partly)
    - Read when you add a calculation, background work, an edit of the project, or code that writes results into the live project
    - Rule: no app code calculates on the GUI thread, and nothing writes a calculation's result into the live project except `edi::publish`. Background work goes through `edi::work::Worker`; a result that is no longer the newest request is never shown.
- **[0070](0070-a-held-slider-draws-only.md) A held slider calculates and draws, nothing else** (Accepted; built: yes)
    - Read when you add work that runs when a parameter changes, or change the parameter slider
    - Rule: work that follows a parameter value (texts, tables, spelling, the assistant's context, anything a page derives from the project) runs on release of a drag, not on each step. A new per-step cost needs a measured reason.
- **[0102](0102-the-ui-update-rule.md) The UI update rule** (Accepted; built: partly)
    - Read when you add or change a chart, table or page that refreshes, loads data or can be hidden
    - Rule: a new chart, table or page follows the five rules below: it does no work while hidden, refreshes only what is on screen, never builds data on the GUI thread, shows at most one swap per frame, and lays out its frame before its data. ...
- **[0110](0110-load-data-off-the-gui-thread.md) Load data off the GUI thread** (Accepted; built: yes)
    - Read when you add a way to load measured data, or read a data file in the app
    - Rule: a new way to load measured data reads and copies its files in the background job of this ADR and settles once with `dataLoadSettled`; nothing parses a data file on the GUI thread, and the web app checks a file's size before reading it.

## App interface

- **[0005](0005-gui-base-injection-seams.md) GUI-base injection seams (the base stays generic)** (Accepted; built: partly)
    - Read when you change the pinned GUI base library, or want to put an edi page, name or session into it
    - Rule: The GUI base stays generic. edi injects its pages, `ApplicationInfo`, and session layer through the base's seams; never push an edi-specific into the `gui-components` layer. CI grep gate: no `easydiffraction`/`EasyApp` identity in the base layer (`grep -Rin -e easydiffraction -e EasyApp <base-path>` → nothing).
- **[0006](0006-wasm-web-parity.md) WASM/web parity (build & render everywhere)** (Accepted; built: partly)
    - Read when you add an app feature that must also work in the browser, or one that can work only on the desktop
    - Rule: A new app feature must build and render on the WASM target — no QtWebEngine, a WASM-safe settings/persistence façade, GPU-capable charts. A "desktop-only" feature is an explicit, feature-gated exception recorded in the task packet, never a silent default.
- **[0010](0010-parameter-metadata-and-vocabulary.md) One parameter vocabulary, with metadata on the parameter** (Accepted; built: yes)
    - Read when you add or rename a parameter, or change its unit, limits, display or tags
    - Rule: every public parameter name appears once across edi's surfaces — Python attribute, identity path, `.edi` item and crysta seam label agree leaf-for-leaf — and every `Parameter` a model carries points at a committed `ParameterSpec` declaring `units`, `validator`, `display` and `tags`. ...
- **[0015](0015-edi-app-stack.md) The edi app: easydiffractionbeta's pages on one C++/QML host over gui-components** (Accepted; built: partly)
    - Read when you add an app page, a view-model member, a sidebar group or a selector, or move the GUI base library to another commit
    - Rule: a page member the app shows is a typed view-model member over a core call — never a `QVariant`/JSON bag, never a product rule written in `app/`; a sidebar group is one `.edi` category of the block (or a named non-category part); a selector offers the core's supported set for the block's type. ...
- **[0017-app](0017-app-gui-design.md) The edi app's GUI design: layout, naming, colours and icons** (Accepted; built: partly)
    - Read when you add or change a page, tab, sidebar group, button, icon, dialog, preference or status item of the app
    - Rule: a new page, group, field or button follows the layout, naming, colour and icon rules below; a change to one of them changes this ADR in the same commit.
- **[0023](0023-web-build.md) The app as a WebAssembly site** (Accepted; built: yes)
    - Read when you change the web build, link a new Qt module, or use threads or files in the browser
    - Rule: the app builds with Qt's multithreaded wasm kit from the same source tree as desktop. Work runs through `edi::work::Worker` (ADR-0020), preserving asynchronous publication. Browser file access uses `WebFiles`; new linked Qt modules join `EDI_WASM_QT_MODULES`.
- **[0029-listview](0029-listview-tables.md) ListView tables** (Accepted; built: not stated)
    - Read when you add or change a table in the app: its rows, cells, columns or widths
    - Rule: Use those ListView types for every edi table, including dialogs and project lists.
- **[0030-parameter](0030-parameter-filter-subsets.md) Parameter filter subsets** (Accepted; built: not stated)
    - Read when you change the category filter of the Analysis parameter table
    - Rule: Keep one menu level. Structure and Experiment titles use the bundled bold text font.
- **[0031-application](0031-application-settings-and-per-page-settings.md) Application settings and per-page settings** (Accepted; built: partly)
    - Read when you add a preference or setting and must choose between the app's own store and the project file
    - Rule: a setting about how the app looks or behaves on this machine goes in the app-settings store, never in a project's `.edi` files; a setting that changes what a project calculates or fits goes in the project.
- **[0033](0033-display-glyphs-from-bundled-fonts.md) Display glyphs from bundled fonts** (Accepted; built: not stated)
    - Read when you show a new character, symbol, icon or legend mark in the app
    - Rule: Every character the app displays exists in the bundled font that draws it, at the face it is drawn with.
- **[0037](0037-exact-fractions-and-constrained-values-on-screen.md) Exact fractions and constrained values on screen** (Accepted; built: no)
    - Read when you show a coordinate or another value that symmetry fixes, such as one third
    - Rule: A value fixed by symmetry is shown as its exact fraction wherever edi displays it for reading: the parameter tables, the text views and the HTML and PDF report.
- **[0040](0040-automatic-background-estimation.md) Automatic background estimation** (Accepted; built: yes)
    - Read when you change automatic background estimation, its settings, or editing of estimated background points
    - Rule: The engine estimates; edi reads its own model.
- **[0045](0045-fit-results-tables-and-agreement-factors.md) Fit results tables and agreement factors** (Accepted; built: yes)
    - Read when you change the fit results dialog, its tables, or how agreement factors are named and ordered
    - Rule: Two tables. The summary table keeps the rows down to the global reduced χ²: the overall status, the fitting time (written `1.3 s`), the iterations and the goodness of fit.
- **[0046](0046-analysis-sidebar-scan-controls-and-filters.md) Analysis sidebar: scan controls and parameter filters** (Accepted; built: yes)
    - Read when you change the Analysis sidebar: scan controls, the parameter filters, or when Fit and the free boxes are enabled
    - Rule: Scan-only controls. The Evolution tab and the Reset and Follow buttons are shown only when the fitting mode is sequential or independent: they act on a scan's datasets one by one.
- **[0051](0051-names-and-numbers-from-the-dictionary.md) Every name and number on screen comes from crysta's dictionary** (Accepted; built: partly)
    - Read when you show a label, unit, tooltip, selector value or number of a project item on any surface
    - Rule: a label, selector value or number of a `.edi` item on any surface comes through the display bridge (`core/include/edi/display.hpp`). `tools/checks/display_sources.py` refuses a copied name or a rounding of its own, and an exception names its file, its text and the reason in `data/display-format-exceptions.json`.
- **[0059](0059-defined-background-editing.md) Defined line-segment background editing** (Accepted; built: partly)
    - Read when you change how background points are added, moved or removed, by a user or by the assistant
    - Rule: A typed `BackgroundPointInput` names add/update/remove, exact anchor ID and explicit position/intensity/free values where applicable.
- **[0061](0061-linked-parameter-reference.md) Dictionary-backed parameter reference and context help** (Accepted; built: yes)
    - Read when you link a parameter, tooltip or tag to its documentation, or change the generated parameter reference
    - Rule: `Session.documentationUrl(uid)` returns a link to the parameter's anchor in the documentation's parameter reference, only for a uid the dictionary knows; anything else gets an empty URL and a disabled button.
- **[0062](0062-run-log-and-crash-detection.md) A log of every run, and crash detection** (Accepted; built: partly)
    - Read when you log a message, report an error to the user, or change crash detection
    - Rule: Every Qt message of a run, from C++, from QML and from what the app reports of crysta's calculations, goes through one message handler (`RunLog`, installed by `main` before the QML engine starts).
- **[0063](0063-help-and-feedback.md) One Help and feedback form** (Accepted; built: yes)
    - Read when you change the feedback form, the survey prompt, or what is sent from a user's computer
    - Rule: One form, Help and feedback, opened from Home and from the crash popup (ADR-0062).
- **[0066](0066-finding-a-control-by-name.md) Finding a control by its object name** (Accepted; built: yes)
    - Read when you look up an app control by name in a test, a tutorial or a demo script
    - Rule: `app/src/item_locator.hpp` is the one way to find a control by name.
- **[0076](0076-tooltip-levels-and-the-app-bar.md) Tooltip levels and the app bar** (Accepted; built: partly)
    - Read when you add a tooltip or warning to a control, or change when tooltips appear
    - Rule: a new control gives its text to its base owner (point 6) and, where its label or icon already says what it does, sets `toolTipSelfExplanatory`; a popup of its own, where no base owns one, sets `requested` and `selfExplanatory`, and never binds `visible` itself or reads `showToolTips`.
- **[0077](0077-popup-and-message-checklist.md) Popups, tooltips and messages: a checklist** (Accepted; built: partly)
    - Read when you add or edit a popup, a tooltip or a message
    - Rule: a change that adds or edits a popup, a tooltip or a message goes through this list for what it touches.
- **[0103](0103-adaptive-layout-by-window-width.md) Adaptive layout by window width** (Accepted; built: yes)
    - Read when you add a control, column, status item or dialog, or change what happens in a narrow window
    - Rule: a new control, column or status item declares its priority and its column type; nothing sizes itself from its content at run time, except a column of names, IDs or file names, which takes its text's width (T5); the work to find a table's column widths never grows with its rows, and only the shared table code measures them (T5); layout decisions read the one width range, never a private width test.
- **[0104](0104-label-registry.md) The label registry** (Accepted; built: partly)
    - Read when you add a fixed label or table header to the app, or need a shorter form of one
    - Rule: a new fixed label has a row in `app/data/labels.tsv` and shows through `AdaptiveLabel` (a table header through `HeaderLabel`); a short form is entered in the registry, never as a literal at the call site. ...
- **[0105](0105-declared-columns.md) Declared columns** (Accepted; built: partly)
    - Read when you add a table or a column to the app's sidebar
    - Rule: a new sidebar table declares a kind for every column and, for each text column, the model role or the function of the row it shows (`DataTable.columnTexts`); a column that cannot name one says why in a comment.
- **[0117](0117-seasonal-home-decorations.md) Seasonal Home decorations** (Accepted; built: yes)
    - Read when you add or change a seasonal decoration of the Home page
    - Rule: Seasons are dated ranges on the Copenhagen calendar.
- **[0118](0118-the-info-tab.md) The Info tab** (Accepted; built: yes)
    - Read when you add a group that shows what the program found or calculated, and choose its sidebar tab
    - Rule: A sixth sidebar tab, Info, between Extra and Text.
- **[0125](0125-bundled-fonts-for-public-text.md) Bundled fonts for public text** (Accepted; built: yes)
    - Read when you write text for the app or a tutorial with an unusual character, arrow or separator
    - Rule: Authored app text uses glyphs in the bundled font chain for that text. Tutorial directions use the PT Sans separator or name the controls in words.
- **[0127](0127-shared-icon-fonts.md) Shared icon fonts for the app and website** (Accepted; built: yes)
    - Read when you add or change an icon in the app, the website or a report
    - Rule: no rule line
- **[0132](0132-text-fonts-with-built-in-fallback.md) Text fonts with built-in fallback** (Accepted; built: yes)
    - Read when you change the bundled text fonts, or add a character that they lack
    - Rule: Every character the app displays must have a glyph in the bundled face that draws it.
- **[0139](0139-parameter-names.md) Parameter names** (Accepted; built: yes)
    - Read when you add a fittable parameter to the app, or change a parameter's name on screen
    - Rule: a new fittable parameter gets a row in `app/data/parameter_names.tsv` with its full name, its Analysis name and its sidebar title; QML never spells a parameter's name itself.
- **[0140](0140-text-roles.md) Text roles** (Accepted; built: yes)
    - Read when you give a text a colour or size in QML
    - Rule: a text takes its colour from a text role of `EaStyle.Colors`; `tools/checks/text_colours.py` (run by `pixi run lint`) refuses a colour literal for text in `app/qml`.
- **[0151](0151-atom-type-dialog.md) The Atom type dialog** (Accepted; built: yes)
    - Read when you change how a site's atom type is chosen, or show isotopes and their abundances or scattering values
    - Rule: a site's atom type is chosen in this one dialog, which offers only the types every linked experiment computes with; scattering values come from the table the structure reads, never from the file of abundances.
- **[0173](0173-limits-of-a-parameter.md) Limits of a parameter: what may be typed, and what the fit may reach** (Proposed; built: no)
    - Read when you add a fit parameter, change a limit, or change how a fit ends, is shown or is saved
    - Rule: Every parameter that a fit can free has a physical range, which says what a user may type, a fit range, which says what a fit may reach, and a largest step, the most it changes in one step of a fit.

## Plots

- **[0017-app](0017-app-gui-design.md) The edi app's GUI design: layout, naming, colours and icons** (Accepted; built: partly)
    - Read when you add or change a page, tab, sidebar group, button, icon, dialog, preference or status item of the app
    - Rule: a new page, group, field or button follows the layout, naming, colour and icon rules below; a change to one of them changes this ADR in the same commit.
- **[0021](0021-pattern-presentation.md) The pattern presentation: one description every renderer draws** (Accepted; built: partly)
    - Read when you add a series, scale, tick row or style to a pattern chart, or write a new pattern renderer
    - Rule: a pattern renderer draws only what `edi::present_pattern` returns. It computes no value, chooses no colour and decimates nothing itself. A new series, scale or style is added to the description, never to one renderer.
- **[0038](0038-colour-schemes-and-their-rules.md) Colour schemes and their rules** (Accepted; built: yes)
    - Read when you add or change a colour of an experiment, structure, curve or export
    - Rule: The 2026-10-26 revision replaces the five Edi palettes and their separate measured and structure groups.
- **[0044](0044-pattern-charts-and-excluded-regions.md) Pattern charts and excluded regions** (Accepted; built: yes)
    - Read when you change the pattern charts, their axes and areas, or how excluded regions are stored and drawn
    - Rule: Excluded rows carry no derived values.
- **[0047](0047-element-colours-readable-in-2d.md) Element colours readable in 2D** (Accepted; built: yes)
    - Read when you draw an element colour in a table, chart or label instead of on a 3D sphere
    - Rule: One rule. Wherever an element colour is drawn in 2D, it is the scheme colour with its Oklab lightness moved by the least amount that gives at least 2:1 contrast (WCAG 2) with the background it is drawn on, towards black or white, whichever the background contrasts with more.
- **[0084](0084-two-palettes-and-the-gradient-rule.md) Two palettes, and a gradient for many datasets** (Accepted; built: yes)
    - Read when you add or change a palette, a series colour, or colours for many datasets
    - Rule: Two palettes, Main the default. Main and Colour-blind safe, stored in `data/palettes/main.tsv` and `colour-blind-safe.tsv` with their provenance in `data/palettes/PROVENANCE.md`.
- **[0090](0090-pattern-x-axes.md) Pattern x axes: 2θ or TOF, d, Q and sinθ/λ** (Accepted; built: partly)
    - Read when you add or change the x axis of a pattern chart, scan view or report
    - Rule: Every axis other than the native one is drawn from the d-spacing capture (ADR-0044): crysta's d column and each tick's reflection d.

## Tutorials, examples and docs

- **[0031-example](0031-example-metadata-and-filters.md) Example metadata and filters** (Accepted; built: not stated)
    - Read when you change the facts, tags or filters shown for the bundled examples, or choose which projects are bundled
    - Rule: no rule line
- **[0033](0033-display-glyphs-from-bundled-fonts.md) Display glyphs from bundled fonts** (Accepted; built: not stated)
    - Read when you show a new character, symbol, icon or legend mark in the app
    - Rule: Every character the app displays exists in the bundled font that draws it, at the face it is drawn with.
- **[0048](0048-one-example-catalogue.md) One example catalogue** (Accepted; built: yes)
    - Read when you add, rename or remove an example project, or connect one to a tutorial or a command-line test
    - Rule: One registry. `docs/user/cli/projects.yml` lists every project.
- **[0054](0054-experiment-description.md) Each experiment describes itself** (Accepted; built: yes)
    - Read when you add or change what an experiment says of its sample, dimensionality, polarisation, instrument or facility
    - Rule: The model. `ExperimentType` holds `dimensionality` and `polarisation`, the instrument its `name` and `facility`, each as declared and empty until declared.
- **[0060](0060-scripted-gui-documentation-captures.md) Scripted GUI documentation captures** (Accepted; built: partly)
    - Read when you make or change screenshots for the documentation, or a capture plan
    - Rule: `edi_app --docs-capture OUTPUT` runs the bundled `app/docs/y2o3-spodi.js` plan; `--docs-script FILE` runs another plan with the same schema.
- **[0061](0061-linked-parameter-reference.md) Dictionary-backed parameter reference and context help** (Accepted; built: yes)
    - Read when you link a parameter, tooltip or tag to its documentation, or change the generated parameter reference
    - Rule: `Session.documentationUrl(uid)` returns a link to the parameter's anchor in the documentation's parameter reference, only for a uid the dictionary knows; anything else gets an empty URL and a disabled button.
- **[0064](0064-built-in-tutorials.md) Built-in tutorials as written steps** (Accepted; built: partly)
    - Read when you add or change a step of a tutorial inside the app, its checks or its temporary project
    - Rule: The tutorials are one file, `app/tutorials/manifest.json`.
- **[0065](0065-public-site-and-contributor-docs.md) The public site and the contributor documentation** (Accepted; built: yes)
    - Read when you add or move a documentation page, or change how the public site is built
    - Rule: The public site lives in `website/`: the site in `website/surfaces/` (`mkdocs.yml`, `docs/`, `overrides/`), its generators (`render_*.py`, `import_gui_captures.py`, `capture_*.py`), its checks and its design notes and ADRs.
- **[0075](0075-one-collection-download-implementation.md) One collection download implementation** (Accepted; built: yes)
    - Read when you download from the example collection, or give a new interface access to it
    - Rule: a new interface or feature that reads EasyDiffraction's collection supplies only a transport and its presentation; choosing the location, falling back, resolving an id or a listing number, checking size and digest, choosing where a file goes and unpacking an archive happen once, in the core.
- **[0080](0080-the-case-record.md) The case record** (Accepted; built: partly)
    - Read when you use a verification case in a tutorial, a docs page or the collection, or copy a value from one
    - Rule: a tutorial, docs page or collection entry learns a case's files, start, pinned values and tutorials from its record, built by `tools/checks/case_records.py`; nothing keeps its own list of cases or copies a value the record holds.
- **[0082](0082-built-in-tutorials-from-the-docs-plans.md) Built-in tutorials generated from the docs plans** (Superseded by 0119; built: partly)
    - Read when you look for the origin of the step kinds of tutorials in the app; 0119 holds the current rules
    - Rule: a built-in tutorial is generated from its case's docs plan (`tools/docs/app_tutorial_plan.py`), never written by hand; a new kind of action in a plan gets its step kind here before any tutorial uses it.
- **[0092](0092-about-page.md) About page** (Accepted; built: yes)
    - Read when you edit the About page or its list of contributors
    - Rule: Text. The page is written by Andrew Sazonov in the first person: where he works, how the project began in 2019, the design feedback from Design Psychology, the contributors, testers and users, and an invitation to take part (write directly, the feedback form, the survey).
- **[0119](0119-lesson-records.md) Lesson records and the learning path** (Accepted; built: yes)
    - Read when you add, move or edit a lesson, on the website or in the app
    - Rule: Seven sections, 36 lessons. 1 Getting started (1.1-1.3), 2 Structures (2.1-2.5), 3 Powder diffraction (3.1-3.11), 4 Single-crystal diffraction (4.1-4.3), 5 Magnetic structures (5.1-5.5), 6 Several phases and datasets (6.1-6.6), 7 AI assistant (7.1-7.3).
- **[0120](0120-tutorial-inspection-before-a-release.md) Tutorial inspection before every release** (Accepted; built: partly)
    - Read when you inspect the tutorials before a release, or change what that inspection must cover
    - Rule: Before every release, after `dev` is green and before the release pull request (ADR-0115 point 5), every lesson and every tour is replayed on the release candidate: every app tutorial is walked by Next alone, with a settled capture of each card at 1440×900 and 1024×700 in the light theme, and the assistant lessons also have a walk with a connected provider;
- **[0125](0125-bundled-fonts-for-public-text.md) Bundled fonts for public text** (Accepted; built: yes)
    - Read when you write text for the app or a tutorial with an unusual character, arrow or separator
    - Rule: Authored app text uses glyphs in the bundled font chain for that text. Tutorial directions use the PT Sans separator or name the controls in words.
- **[0127](0127-shared-icon-fonts.md) Shared icon fonts for the app and website** (Accepted; built: yes)
    - Read when you add or change an icon in the app, the website or a report
    - Rule: no rule line
- **[0132](0132-text-fonts-with-built-in-fallback.md) Text fonts with built-in fallback** (Accepted; built: yes)
    - Read when you change the bundled text fonts, or add a character that they lack
    - Rule: Every character the app displays must have a glyph in the bundled face that draws it.

## Assistant

- **[0055](0055-assistant-controller-and-tools.md) Assistant controller and tools** (Implemented; built: yes)
    - Read when you add an assistant tool, let the assistant edit, fit, undo or save, or save, copy or export a project while it works
    - Rule: no rule line
- **[0056](0056-subscription-provider-connections.md) Subscription provider connections** (Accepted; built: partly)
    - Read when you change how the assistant signs in, or where its credentials are stored
    - Rule: no rule line
- **[0057](0057-assistant-panel-and-history.md) Assistant panel and conversation history** (Accepted; built: partly)
    - Read when you change the assistant panel, its conversation, context approval, saved history, work reports or project closing
    - Rule: no rule line
- **[0058](0058-assistant-product-skills.md) Versioned assistant product guidance** (Accepted; built: partly)
    - Read when you add or edit a skill or product guidance that the assistant reads
    - Rule: Maintain one editable collection at data/assistant/skills/index.json and <id>/SKILL.md.
- **[0059](0059-defined-background-editing.md) Defined line-segment background editing** (Accepted; built: partly)
    - Read when you change how background points are added, moved or removed, by a user or by the assistant
    - Rule: A typed `BackgroundPointInput` names add/update/remove, exact anchor ID and explicit position/intensity/free values where applicable.
- **[0066](0066-finding-a-control-by-name.md) Finding a control by its object name** (Accepted; built: yes)
    - Read when you look up an app control by name in a test, a tutorial or a demo script
    - Rule: `app/src/item_locator.hpp` is the one way to find a control by name.
- **[0107](0107-voice-input-with-a-local-whisper-model.md) Voice input with a local Whisper model** (Accepted; built: yes)
    - Read when you change voice input, its speech model or its recording
    - Rule: Engine. whisper.cpp release `v1.9.6`, which includes ggml.
- **[0108](0108-assistant-providers-and-accounts.md) Assistant providers and accounts** (Accepted; built: yes)
    - Read when you add an assistant provider, account or runtime, or change how one reaches edi's tools
    - Rule: an assistant runtime is reached only through an `AssistantProvider`, which maps it onto edi's assistant protocol; every runtime reaches edi's tools only through edi's one catalogue, guard and dispatcher, by Codex's `dynamicTools` for ChatGPT and by edi's MCP tool server for the others. edi chooses each account's config home but never reads, copies, stores or passes the credentials inside it.
- **[0124](0124-assistant-fitting-sequence-research-and-instructions.md) The assistant's fitting sequence, research and instructions** (Accepted; built: partly)
    - Read when you change the stages of the standard fit, or the instructions every assistant provider receives
    - Rule: a fit the assistant runs for the user goes through `run_fit_sequence`; a new fit kind or experiment type adds its stages to the sequence's table (ADR-0171), never to a skill or to one provider's instructions. Every provider receives the one text in `data/assistant/instructions.md`.

## Python and command line

- **[0007](0007-cli-surface.md) CLI surface (C++, Python-free)** (Accepted; built: partly)
    - Read when you add or change a command, an option or printed output of the command line
    - Rule: The product CLI is C++ and Python-free, lives in `edi/cli`, and is a thin `main()` over the C++ product core (ADR-0009) — no product logic of its own, no Python runtime.
- **[0011](0011-public-surface-necessity-rule.md) Every public Python member resolves to diffraction-lib or to a justified deviation** (Accepted; built: not stated)
    - Read when you add, rename or remove a public Python class, function, property or module
    - Rule: Every non-underscore module name and every member of every class-like name carries a necessity verdict, committed in `data/python-surface.json` (schema 4) beside its audience verdict: `keep by=counterpart` — the diffraction-lib entity it implements (anchor `0ffba46f`), tied to this exact class or member by the committed entity map or the anchor's inheritance table;
- **[0079](0079-python-package-for-tutorials.md) The Python package for tutorials** (Accepted; built: partly)
    - Read when you add to the Python package for notebooks: creating a project, loading data, or a display call
    - Rule: a notebook chart or table is a view of the report model drawn by the report's own writer and `report.js` (ADR-0036); no Python code draws a chart, lays out a table or picks a colour itself. A new display call adds a view kind to `report_view_html`, never a second renderer.

## Web app

- **[0006](0006-wasm-web-parity.md) WASM/web parity (build & render everywhere)** (Accepted; built: partly)
    - Read when you add an app feature that must also work in the browser, or one that can work only on the desktop
    - Rule: A new app feature must build and render on the WASM target — no QtWebEngine, a WASM-safe settings/persistence façade, GPU-capable charts. A "desktop-only" feature is an explicit, feature-gated exception recorded in the task packet, never a silent default.
- **[0023](0023-web-build.md) The app as a WebAssembly site** (Accepted; built: yes)
    - Read when you change the web build, link a new Qt module, or use threads or files in the browser
    - Rule: the app builds with Qt's multithreaded wasm kit from the same source tree as desktop. Work runs through `edi::work::Worker` (ADR-0020), preserving asynchronous publication. Browser file access uses `WebFiles`; new linked Qt modules join `EDI_WASM_QT_MODULES`.
- **[0030-browser](0030-browser-files-in-wasmfs.md) The browser's files live in WasmFS** (Accepted; built: yes)
    - Read when you read or write files in the web app, from C++ or from the page's JavaScript
    - Rule: code that reads or writes the page's files does it through the C library (or Qt over it) from whatever thread it runs on; JavaScript that touches the page's files uses the `FS` calls WasmFS keeps under `FORCE_FILESYSTEM` (`mkdir`, `mkdirTree`, `writeFile`, `readFile`, …).
- **[0052](0052-project-folders-archives-and-opening.md) Project folders, archives and opening** (Accepted; built: partly)
    - Read when you open, save, export, unpack or recover a project, or add another project archive or saving route
    - Rule: a project is one folder; every surface reads and writes a project archive through the core's `project_archive` functions and saves through `adopt_saved_project` after the write, so no surface gets a second archive format or a save the others cannot reopen identically.
- **[0100](0100-untitled-operation.md) Naming and first saving of untitled work as one operation** (Accepted; built: yes)
    - Read when you change how new work gets its name and folder, or its first save
    - Rule: One operation per request. `UntitledOperation` (`app/src/untitled_operation.{hpp,cpp}`) holds an `id`, unique within the session; its owner (the untitled project and its replacement generation); its origin (manual Create, Save, guard Save for Close, Quit, Replace or Open, or the assistant's Create); the dialog's form; its destination; and its state.

## Build, CI and release

- **[0008](0008-minimized-external-deps.md) Minimized external deps + permissive (BSD-3) licence** (Accepted; built: partly)
    - Read when you add a library, a tool that ships with a product, or code under another licence
    - Rule: A new runtime dependency requires justification against the minimized-deps goal (prefer Qt / the standard library / crysta; vendor a small permissive shim over adding a heavy dependency). Record the dependency + rationale in the task packet; the reviewer checks it.
- **[0015](0015-edi-app-stack.md) The edi app: easydiffractionbeta's pages on one C++/QML host over gui-components** (Accepted; built: partly)
    - Read when you add an app page, a view-model member, a sidebar group or a selector, or move the GUI base library to another commit
    - Rule: a page member the app shows is a typed view-model member over a core call — never a `QVariant`/JSON bag, never a product rule written in `app/`; a sidebar group is one `.edi` category of the block (or a named non-category part); a selector offers the core's supported set for the block's type. ...
- **[0017-prebuilt](0017-prebuilt-crysta-sdk.md) edi consumes crysta as a pinned, prebuilt C++ SDK** (Superseded by 0083; built: partly)
    - Read when you look up why an older text speaks of a downloaded engine build; 0083 replaced this ADR
    - Rule: No edi path compiles crysta, except a build the native SDK cannot serve, which compiles the pinned SDK's own source (`build/crysta-src`) and never a working tree: the ThreadSanitizer tree (ADR-0020 §3) and the WebAssembly builds (ADR-0023). ...
- **[0067](0067-whats-new.md) What's new from one dated changelog** (Accepted; built: yes)
    - Read when you write a changelog entry, or change the What's new window
    - Rule: `website/surfaces/docs/changelog.md` is the one place changes are written.
- **[0071](0071-desktop-installers.md) Self-contained desktop installers** (Accepted; built: not stated)
    - Read when you change the desktop installers, their components, or the checks they must pass before publication
    - Rule: Use Qt Installer Framework 4.11.0, the latest published release at implementation time, to produce offline qualification installers, followed by online-only distribution installers.
- **[0072](0072-calendar-releases-and-application-updates.md) Calendar releases and application updates** (Accepted; built: not stated)
    - Read when you change release notes, the update check, or how an installed app updates itself
    - Rule: *Superseded by ADR-0106 (`YY.N`):* use `YYYY.MM.SEQUENCE`: a four-digit year, release month and zero-based release sequence within that month.
- **[0073](0073-portable-utc-timestamps.md) Portable UTC timestamps** (Accepted; built: partly)
    - Read when you read, write or convert a time stamp in C++
    - Rule: Use one private UTC conversion helper for project metadata, report-model creation and saved report timestamps.
- **[0074](0074-portable-bundled-text.md) Portable bundled text** (Accepted; built: partly)
    - Read when you embed a text or data file in the program, such as a table, palette or script
    - Rule: All product resource families use one CMake byte serializer.
- **[0083](0083-edi-builds-crysta-in-its-own-ci.md) edi builds crysta's SDK in its own CI** (Accepted; built: partly)
    - Read when you change how edi's CI builds the engine, moves its pinned commit, or stores and prints its build output
    - Rule: an edi job or product that needs crysta takes the archive of the pinned commit from its public release and reads the source only through `.github/actions/crysta-source`.
- **[0091](0091-code-signing.md) Code signing and notarisation on macOS and Windows** (Accepted; built: yes)
    - Read when you add a program, library or download that must be signed, or change the signing in the release
    - Rule: Identity. The app is signed as the European Spallation Source:
- **[0093](0093-cpp-warnings-and-static-checks.md) C++ warnings as errors, clang-tidy and cppcheck** (Accepted; built: yes)
    - Read when you write C++ that a compiler warning, clang-tidy or cppcheck reports, or want to silence a check
    - Rule: new C++ in edi builds without a warning under `EDI_WERROR`, and passes clang-tidy and cppcheck; a finding is fixed, or the line names the check it silences and why.
- **[0106](0106-versions-and-checksum-updates.md) Versions YY.N and checksum updates** (Accepted; built: partly)
    - Read when you number, plan or publish a release, or change how installed files are compared for an update
    - Rule: A release is `YY.N`: the year's last two digits and a counter within the year, with no zero padding (26.17, 26.18, then 27.1 in January).
- **[0109](0109-replacing-the-maintenance-tools-own-files.md) Replacing the Maintenance Tool's own files during an update** (Accepted; built: partly)
    - Read when you change how an update replaces the Maintenance Tool, or recovers after an interrupted one
    - Rule: One lock for every writer of the tool's files.
- **[0111](0111-updates-carry-only-changed-components.md) Updates carry only the components that changed** (Accepted; built: partly)
    - Read when you add an installer component, or change what goes into one or when it is offered as an update
    - Rule: A component's input identity is a sha256 over what it is built from, never over the built bytes: its metadata folder, with `Version` and `ReleaseDate` taken out of `package.xml`;
- **[0112](0112-crysta-checks-run-in-edi-ci.md) crysta's checks run in edi's CI** (Superseded by 0148; built: partly)
    - Read when you add or change a check of the engine that runs in edi's CI
    - Rule: none in edi. A crysta check is added in the public crysta repository (ADR-0148).
- **[0113](0113-utf-8-paths-on-windows.md) UTF-8 paths on Windows** (Accepted; built: yes)
    - Read when you pass a file path between Python, C++, Qt and Windows, or add a Windows executable
    - Rule: a narrow string that holds a path is UTF-8 everywhere in edi; a new Windows executable gets the manifest from the build without asking for it, and the Python module turns every path argument into the narrow text core expects through its one conversion.
- **[0121](0121-ci-builds-once-then-balanced-shards.md) CI builds once per platform, then runs balanced test shards** (Accepted; built: partly)
    - Read when you change CI build jobs, test shards, their balance or their time limits
    - Rule: The same shape on every platform, in `ci.yml` and in the public crysta repository's tests (ADR-0148): one build job (edi and crysta built once and kept as an artifact), then test shards that take that build, the static checks (clang-tidy, cppcheck, the runtime audit) beside the shards, then one report that names every failure of every shard (`Report`, ADR-0112's jobs included).
- **[0123](0123-publish-documentation-from-the-release-tag.md) Publish documentation from the release tag** (Accepted; built: partly)
    - Read when you publish the public site, or change which version of the documentation it shows
    - Rule: A published stable release builds the public site from its Git tag.
- **[0128](0128-fast-dev-checks-and-full-ci.md) Fast dev checks and full CI** (Accepted; built: partly)
    - Read when you change which tests a pull request, dev or the nightly runs, or record a known failing test
    - Rule: The fast route uses the pull request's base and tested merge tree, or the two ends of the push.
- **[0131](0131-one-hdf5-build-for-every-platform.md) One HDF5 build for every platform** (Accepted; built: partly)
    - Read when you read or write HDF5 or NeXus files, or change the HDF5 library or its version
    - Rule: edi reads HDF5 only through the library this ADR pins, built from source in edi's own build on every platform; a feature never depends on a system or package-manager HDF5, an HDF5 filter plugin loaded at run time, or a newer HDF5 than the pin.
- **[0133](0133-focused-native-replays.md) Reuse dev's Linux native build for focused replays** (Accepted; built: partly)
    - Read when you rerun a few tests on an existing Linux build instead of a full CI run
    - Rule: The Linux producer in ADR-0121 already packs the Ninja build and both doctest runners.
- **[0147](0147-ci-routes-and-required-steps.md) CI routes, their required jobs and steps, and every test's outcome** (Accepted; built: partly)
    - Read when you add, rename or remove a CI job or step, or a test disappears from CI
    - Rule: The pull request from `dev` to `main` runs the content check alone, and a push to `main` runs no tests: `main` receives the tree the candidate tested.
- **[0148](0148-crysta-built-in-its-own-public-repository.md) crysta is built in its own public repository** (Accepted; built: partly)
    - Read when you change how edi obtains the engine: its archives, its public repository or its version; until it is built, 0083 and 0147 hold
    - Rule: edi neither builds nor tests crysta, nor starts such a run. It takes crysta's archives from the public crysta repository, found by its id.
- **[0153](0153-portable-cpp20.md) Portable C++20** (Accepted; built: yes)
    - Read when you write C++ with a compiler-specific feature, a mathematical constant or code for one platform
    - Rule: new C++ is standard C++20 that GCC, Clang and MSVC all accept, and a mathematical constant is spelled from `std::numbers`.

## Process

- **[0101](0101-issue-labels.md) Issue labels for edi's agent flow** (Accepted; built: yes)
    - Read when you label an issue or pull request, or want a new label
    - Rule: The queue. The feedback service gives every issue it files `⚠️ scope needed` and `⚠️ priority needed`; a public issue filed in `enhantica/edi` starts with them too, except that its bug and feature forms set `🐞 bug` and `✨ enhancement` in place of `⚠️ scope needed`.
- **[0115](0115-long-lived-dev-and-stable-main.md) A long-lived `dev` branch and a stable `main`** (Accepted; built: not stated)
    - Read when you choose the branch for a pull request, or prepare a release from dev to main
    - Rule: `main` changes only by a release: the squash of `dev` after `dev`'s full CI is green at its head and every task merged into `dev` since the last release has its review accept. No task merges into `main` directly, and `main` is never rewritten.
