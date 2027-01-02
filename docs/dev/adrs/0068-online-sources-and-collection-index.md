# 0068. Online sources and the collection index

- **Status:** Accepted
- **Date:** 2026-11-04
- **Implementation:** 🟡 Partially implemented — the app's Load ▾ From online database… popup, the sources table, the index
  reader, the index generator, the CLI and Python readers, the Examples list from the collections, the example
  projects and the tutorials' inputs downloaded instead of bundled; the mirror `data.easydiffraction.org` remains
- **Priority:** High

## Context

Structures, experiments and measured data came only from files on disk. Users asked to load a structure from the
Crystallography Open Database and to reach the examples and tutorial data from every interface, including the web
app, which has no files of its own. EasyDiffraction will keep its own collection of structure CIFs, measured data in
several formats and whole projects in a public repository, mirrored at a stable address, and that collection should
also stand in for COD when COD cannot be reached. The collection is small, a few hundred entries at most, so it needs
no database server.

## Decision

- **One Load menu per page.** The Structure and Experiment pages each show one row of three buttons: Load ▾, Create,
  Duplicate. The Experiment menu brings a whole experiment; measured data are loaded into an existing experiment
  from its Datasets cell. Both offer From file…, From online database… and From web address…. The Structure menu offers the same
  for a structure. Each item shows its formats or sources in grey after its name; anything longer is a tool tip. Load
  data… left the experiments table row; its Data file cell shows the file name or "— no data yet".
- **A web address has its own window** (the owner, 2026-12-10): the address, Cancel and OK, with Copy data into the
  project for measured data, and no search or list. What went wrong stands under the address in plain words, never a
  status code alone; a load refused after the window closed, at once or later, brings it back with the address and the
  reason. A folder, here and on this computer, is judged by all its measurements
  (`edi::is_folder_measurement`: the text, NeXus and HDF5, and GSAS types, and for a single crystal `.int` and `.hkl`,
  which FullProf also writes beside powder patterns). The reader that loads them says which are readable
  (`edi::folder_measurement_refusal`): with none the load is refused, one loads as a single file does, and several are
  asked about. The others are left out and named in the details, and so is a file a web folder lists and no longer has
  (404 or 410); one an index lists refuses the load. A file of a listed or a GitHub folder whose name edi does not save
  (ADR-0075) is left out and named too. As separate experiments every readable one is loaded,
  as a scan they must be one kind of text or GSAS file. One that serves an `index.json` is a
  collection, to be added as a source. A file given in the wrong place, here, From file… or dropped on the window, is refused with what it
  holds and where it loads, worded once in `app/src/file_places.cpp`; a CIF given for a structure or an experiment, which it
  may hold, and a type edi does not know keep the loader's own refusal. Both windows hand their files on through `OnlineDelivery`.
- **One popup.** From online database… opens one dialog for all three kinds: a source selector at the top, the fields of the chosen
  source with ID first, Search, and a results table with a Kind column and a Load button per row. COD takes ID, formula
  (Hill notation), elements and space group; a collection takes ID, name, formula and space group for structures and
  ID, name, radiation, technique and instrument for experiments and data. Loading downloads the entry's file into a
  temporary file and hands it to the project's ordinary loaders, `loadStructure`, `loadExperiments` and `loadData`:
  there is no second reader. Load brings a whole experiment; measured data are loaded into an existing experiment
  from its Datasets cell. When a source cannot be reached, the popup says so and offers the next
  source that holds the same kind. Unreachable is decided by the failure's class, never by a list of codes: a
  transport, proxy or server failure, or any 5xx answer; a 404 or a refused request is an answer, reported as such.
- **A sources table in Preferences.** Two rows are built in: COD (`https://www.crystallography.net/cod`) and
  EasyDiffraction's collection, one source with two locations in order, GitHub (`enhantica/edi-data`) then the
  mirror `https://data.easydiffraction.org` (the owner, 2026-11-04): a request uses the first and falls back to the
  next only when it is unavailable, by the same outage classes as a source, and "cannot be reached" is said only
  when every location failed. The index, the examples, the tutorials, Python and the CLI share the rule.
  **The desktop app adds a third location, its offline copy** (the owner, 2026-11-10): the installers bundle a copy of
  the collection (`EDI_BUNDLED_COLLECTION`, fetched from `enhantica/edi-data` `main` when the installer is
  built) beside the app, and the built-in source lists it last. The examples and tutorials open from it at once; the
  online locations are asked in the background only for what is new or changed: an example the copy lacks is then
  served online, and a changed file is downloaded and used once it has arrived, so no open waits for the network
  (the owner, 2026-11-17). Offline the copy serves alone. **A large item is not bundled** (the owner, 2026-11-18,
  after two 30 MB WISH zips made the macOS update archive 115 MB, over the download site's 100 MB file limit): a file
  over `EDI_BUNDLED_ITEM_LIMIT` (5,000,000 bytes) is left out of the installed copy and its index entry kept, so the
  app downloads it from the online collection when it is opened (it is not kept between sessions). A linked scan's
  files (an entry of several files, ADR-0130) are left out whatever their size, and the app keeps those it downloads
  in its data cache. Offline, opening
  it says the item is not installed with the app and
  must be downloaded, and the open project stays. The release refuses any repository archive over 95 MB before it
  publishes (`tools/release/promote.py`). A local build takes
  its examples from its own checkout, so one changed with the app opens as changed before it is published:
  `tools/ci/app-build.sh` writes them into `build/collection` with `tools/data/build_collection.py`, and that folder is
  the built-in source's only location, since an online copy would replace every file that differs
  (`EDI_LOCAL_COLLECTION_ONLY`). `EDI_LOCAL_COLLECTION_REF` takes a published edi-data branch instead, cloned into
  `build/edi-data`, and `EDI_LOCAL_COLLECTION` a folder; both are read as the installed app reads its copy.
  `EDI_LOCAL_COLLECTION=off` builds without. CI builds, installers and the web app do not use the checkout's examples;
  the replay of the lessons (`tools/docs/replay_plans.py`) does, so that a card and the example it describes change
  together. The web app, Python and the CLI have no collection copy.
  Small lesson projects can be built into the app from their CLI project files when a lesson needs the current
  app's version. Examples opens those archives directly. This serves simulated NiO before publication and supplies
  the shared extinction coefficients for SENJU and shared phase scales for BEER.
  A row can be disabled; user rows, a name and a URL, can be added, edited and removed. The table persists in the
  settings file (`Online/sources`); a built-in row's name and URL come from the program, so an update can move them.
- **The index.** A collection is plain files in a git repository behind one base URL, with one generated
  `index.json` at its root; any static mirror serves it unchanged. The index is
  `{"schema": "edi-data-index/1", "entries": [...]}`; an entry has `id` (stable within the collection), `kind`
  (`structure`, `experiment`, `data` or `project`), optional `name`, `description`, `formula` (stored in Hill
  notation, when known; counted from the sites' occupancies when no file states it, as `Ba0.5 Co La0.5 O3`; the elements alone when a site's element, occupancy or multiplicity is not known), `elements` (the symbols present, Hill order; read from the formula when absent), `space_group`, `cell` (six numbers), `radiation`, `technique`, `instrument`, `facility` and `source`,
  and `files`, at least one `{path, format, sha256, bytes}` with the path relative to the base URL and the digest
  and size optional but checked when present. The reader in core, `edi/online_index.hpp`, refuses another schema,
  an unknown kind, a repeated id, a non-relative path, a malformed digest or size, or an entry without files, and
  searches an index by the fields above or finds an entry by id. The same reader serves the CLI and Python.
  `tools/data/build_collection.py` populates a collection folder from the bundled examples and the tutorial files,
  writes the index with the hashes, and checks a folder's index against its files; until the data repository
  exists the generated collection lives in `build/collection`, outside the repository.
- **COD through its own service.** A COD search calls `result?format=json` with `id`, `formula`, `el1`…`el8` and `sg`,
  and maps each answer row to an entry whose file is `<id>.cif`. Formula fields are normalised to Hill notation
  before they are sent or compared.
- **A seam for tests and demos.** `--online-source <id>=<url>` on the command line, repeatable, or
  `EDI_ONLINE_SOURCES=<id>=<url>;<id>=<url>` in the environment, points a source at another URL for the run; a
  `file:` URL names a folder holding `index.json` and the files it lists, so a test runs with no network. A COD
  source pointed at a folder is read as a collection. An override is shown in the table and never stored.
  Qt regression tests serve the retained projects under `tests/fixtures/projects` through this same seam.
  Acceptance tests that check published inputs supply a published collection explicitly.

## Consequences

- Online loading reuses the file loaders, so a format the app reads from disk it reads from the web, and nothing else.
- The web app searches and loads through the browser's fetch; a source that forbids cross-origin requests shows as
  unreachable there (a request with no answer at all counts as unreachable in the browser) and the popup offers the
  collection instead. The Examples and the tutorials read collection indexes only, never COD's service, which has
  none.
- The app bundles the examples' catalogue (their metadata and tags), not their projects: an example opens by
  downloading its zip from the first enabled source whose index holds the id, so the desktop and the web app ship
  the same binary and the same data repository serves both. The list shows the
  catalogue's cases only: a source's other `project` entries are not listed as examples (the owner, 2026-11-09).
  `edi.load_collection` and `edi collection list|find|fetch` read the same index, those entries included.
- Every download, in the popup, the Examples list, the tutorials, Python and the CLI, is compared with the size and
  digest its index entry records before a loader sees it; a mismatch is refused with the file named. A file path in
  an index follows one portable grammar (segments of letters, digits, `.`, `_`, `~` and `-`, each starting with a
  letter or digit, joined by single slashes), so no drive, scheme, backslash or parent segment reaches a join.
- Load brings a whole experiment; measured data, from a file or from the web, are loaded into an existing experiment
  from its Datasets cell, or replace what it holds (its type and parameters stay). A first load can be undone; a load
  that replaces measured data asks first and cannot be undone (ADR-0149). The former "New experiment type" group is gone.
- When no source holding projects can be read, the Examples list says so above the rows and opening an example
  fails with the sources' errors; nothing is cached, and the next Open reads the sources again before giving up.
- An example open is asynchronous: the request keeps a tutorial's aside intent and the project it was made against,
  so a later request, Close, Create or Open leaves an older reply inert; `exampleOpenFinished` reports the outcome
  and the Interface tour begins once its example has opened aside. The tutorials' two inputs are staged or saved
  from the collection when a step needs them.
- The collection is `enhantica/edi-data` (GitHub raw as the built-in source, `data.easydiffraction.org` as the
  mirror); `tools/data/build_collection.py populate` writes its content from the examples and the tutorial files.
  Installed apps read it too, so no file may be in a format the last released edi refuses (`newer_formats` there).

## Amendment, 2026-12: button names

The group buttons say what they load: Load structure and Load experiment (Load where the whole label does not fit).
The Datasets group has one Load data button; Create experiment's sections use Load data and Load instrument file.
