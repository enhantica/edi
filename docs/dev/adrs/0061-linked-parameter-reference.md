# 0061. Dictionary-backed parameter reference and context help

- **Status:** Accepted
- **Date:** 2026-10-30
- **Implementation:** ✅ Implemented
- **Priority:** Medium

## Context

The display bridge (ADR-0051) gives the app every parameter name. The parameter field and table cell context menus
already have a button with the parameter's key, but nothing gave it a link. The documentation site needs the same
vocabulary for its parameter reference, and its experiment tags should look like the app's.

## Decision

- `Session.documentationUrl(uid)` returns a link to the parameter's anchor in the documentation's parameter reference,
  only for a uid the dictionary knows; anything else gets an empty URL and a disabled button. The anchor is the uid with
  `.` and `_` replaced by `-`.
- The context menu's key button opens that link. The Analysis table's parameter name opens the same menu on a click. Value editing, the free checkbox and lazy menu creation are
  unchanged.
- `edi_doc_metadata` (an optional build target) prints the linked crysta dictionary as JSON: categories, items, CIF
  names, options and variants. `tools/docs/python-reference.py` lists the Python access path of each item by walking
  the bundled examples. The docs build from these, never from a copied list. The paths are stored in the repository, and
  `pixi run cli-projects` compares them with the built module, so a renamed or new Python name cannot leave them behind.
- Experiment tag labels, glyphs and colours live in `app/examples/tags.json`, read by the Examples table and by the
  docs. Colour supplements the label and never replaces it. The docs draw every chip as the app's `TagChip.qml`
  does: `website/render_experiments.py` reads the registry and that file's tint, border and base colours at each site
  build, so there is no second set of colours. Every docs chip has its entry in the registry, the Features
  page's "All types" included.
- **The parameter popup follows the sidebar** (owner, 2026-11-30). The popup a field or a table cell opens has no
  Full name column. Its top line names the parameter: the short name in colour with its icons, as the Analysis table
  draws it, then the full name, then an external-link icon with the text "docs" that opens the reference above. Under
  it are the inputs, each with its title above as in the sidebar's groups, the titles on one baseline and the
  sidebar's spacing: the value, its s.u. and its range read-only, then Free in a field-high cell with the inputs'
  frame, its box centred, and, in a joint fit, Shared beside it in the same kind of cell.
  A cell that is read-only (a value symmetry sets, the scale of a disabled linked structure) has no Free there, and its
  Shared box is disabled. A derived value keeps Free, disabled (ADR-0103, F3a).

## Consequences

- A new dictionary item gets a documentation link without app changes.
- Tag colours change in one file for both the app and the docs.


The native Analysis parameter-icon prefixes now live in app/src/app_info.cpp rather than
a JavaScript constant in ParameterNames.qml. The metadata importer reads that same declared
C++ prefix table, refuses an unrecognized shape, and records that file's hash in its provenance.
The dictionary exporter still reads the actually linked SDK, and Python paths come from the
actual binding and committed category census. Regeneration removes retired native fields from
current reference tables; legacy input fixtures retain their historical vocabulary.
