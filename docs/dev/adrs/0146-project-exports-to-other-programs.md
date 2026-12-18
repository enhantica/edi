# 0146. Project exports to other programs

- **Status:** Accepted
- **Date:** 2026-12-18
- **Implementation:** 🟡 Partially implemented — the shared export steps, GSAS-II and the first TOPAS writer are in; MAUD and Jana2020 are pending
- **Priority:** High

## Context

Save project as could export a copy for cryspy and FullProf only. Users with GSAS-II, TOPAS, MAUD or Jana2020 had to
rebuild a fitted model by hand. [ADR-0097](0097-gsas-ii-project-import.md) left a GSAS-II writer out because a `.gpx`
is a run of Python pickles, but edi already reads those records as plain data, so it can write the same small subset.

## Decision

- **One list.** [ADR-0098](0098-project-import-from-other-programs.md)'s `project_exporters()` lists every program, in
  the order cryspy, FullProf, GSAS-II, MAUD, Jana2020, TOPAS. The desktop menu, Python's `Project.export` and both
  command lines (`export PROGRAM PROJECT DIRECTORY [--fixed]`) are built from it. The desktop entries stay desktop-only.
- **Always a copy.** An export writes a new folder, `<project>-<program>` in the app, staged aside and moved into
  place whole. A refused or failed export leaves no folder, and an existing folder is never written into.
- **Refuse rather than guess.** What a program cannot hold, or what no source says how to write, is refused by name
  before any file appears.
- **Free directions.** Every free direction of the project is free in the file and nothing else is. A value that
  follows another, through symmetry or a constraint, follows it in the file too, or the export is refused. With
  `--fixed` nothing is free.
- **What comes with the file.** `export_notes.txt` says what was converted, what the program calculates differently
  and what was not checked. A project that holds a fit also gets `fit_results.txt`, with the fit's values and s.u.s
  as they were, whether or not the export is fixed.
- **GSAS-II** (`project.gpx`). The writer emits pickle protocol 2 and names only NumPy's array constructor and
  GSAS-II's `G2VarObj`. What GSAS-II works out from a phase's symmetry and elements and stores in the file (space-group
  records, site symmetry, element data) comes from `data/gsas-ii/tables.json.gz`. `tools/gsas_ii/gpx_tables.py`
  makes that table by running GSAS-II revision `46b3d7b541d344f9506848c37b35737b1a87ddac`, so the file holds GSAS-II's
  own values. The table carries GSAS-II's licence (`data/gsas-ii/LICENSE`, listed in `DEPENDENCIES.md` and
  `THIRD-PARTY-NOTICES` with its acknowledgment of UChicago Argonne, LLC). The writer is checked against that revision
  only.
  A magnetic structure becomes two phases on one cell, as GSAS-II pairs them: the nuclear phase and a magnetic phase
  with the sites that carry a moment. Equivalences tie the cell, positions, occupancies, Uiso, scale and widths of the
  two. The table also holds GSAS-II's magnetic groups of each setting (spin flips and names) and the ions it has a
  magnetic form factor for. A group GSAS-II cannot write, such as a grey group or a black-white lattice, is refused.
- **TOPAS** (`project.inp` and one `.xye` per pattern). Every value has a TOPAS name, and a value that follows another
  is an equation of that name. The peak is TOPAS's `pv` with the TCH widths written as `pv_fwhm` and `pv_lor`
  equations; the instrument's terms and each phase's size and strain keep their own names. The profile is checked with
  rietx's engine, not with TOPAS, and the notes say so.

## Consequences

- A new program is one file in `core/src/` and one list entry; the menus follow.
- Exports are refused often at first, for example a GSAS-II export of a project with free line-segment heights.
  Each refusal says what to change.
- A GSAS-II release that changes its records can make an older export unreadable there; the docs name the revision
  the writer was checked against.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Drive GSAS-II's own Python to write the `.gpx` | Rejected: the app and the CLI do not ship GSAS-II or a Python with NumPy. |
| Work out GSAS-II's symmetry and element records in edi | Rejected: the values would be edi's, not GSAS-II's, and drift from what GSAS-II stores. |
| Write what a program cannot hold as the nearest thing it can | Rejected: a file that silently fits a different model is worse than a refusal. |
