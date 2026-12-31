# 0146. Project exports to other programs

- **Status:** Accepted
- **Date:** 2026-12-18
- **Implementation:** 🟡 Partially implemented — the five exports are in; the profile and scale of a Jana2020 job are unchecked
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
- **Values at the start.** The written copy is what the next calculation would use: constrained values are brought up to
  date and a due automatic background is estimated again. Otherwise a constrained value that no calculation has touched
  since loading would be written as an offset of its constraint. The FullProf and cryspy exports came first and keep
  writing the project as it stands, so their files stay the same.
- **How many atoms.** A site counts as its Wyckoff letter says. FullProf's `Occ` and Jana2020's `ai` hold the
  occupancy times the site's share of the general position, so they are written from the letter. GSAS-II, TOPAS, MAUD
  and cryspy find the number of atoms from the coordinates, each with its own test of when two images are one atom:
  within 2e-4 for GSAS-II, 1e-3 for MAUD, and exactly for cryspy, on the coordinate its file holds as cryspy reads it.
  cryspy 0.21.0 takes the nearest fraction with a denominator up to 100000
  (`C_item_loop_classes/cl_1_space_group_wyckoff.py`, lines 111–113 and 133–135, for each atom from
  `cl_1_atom_site.py`) and compares the images in steps of 1/3000000 (`A_functions_base/structure_factor.py`, lines
  30–50). So 0.166667 is a sixth, and y = 0.2500004 is on the mirror at 1/4. The steps let x, 2x stay one position,
  where the two fractions differ. The writer counts by each program's test and refuses an atom, by name, where the count
  is not the letter's. TOPAS's test is not published, so its count must be the same from 2e-6 to 1e-3.
- **β tensors.** The GSAS-II, TOPAS and Jana2020 files hold U, so a β tensor is written as U = β/(2π² a*ᵢ a*ⱼ),
  component by component: a free β is a free U. A fixed β whose cell is free, and one in a constraint of the project's
  own, are refused, since U would then move differently. MAUD's export takes isotropic displacements only.
- **Phases that take part.** A structure counts when an enabled link of an exported pattern uses it. TOPAS, MAUD and
  Jana2020 leave out the others, with their flags and constraints, and never refuse because of them; GSAS-II holds every
  structure, so it checks them all. A phase with fixed peak coefficients of its own is refused, as each export writes
  one instrument profile for a pattern.
- **TOPAS** (`project.inp` and one `.xye` per pattern). Every value has a TOPAS name, and a value that follows another
  is an equation of that name. The peak is TOPAS's `pv` with the TCH widths written as `pv_fwhm` and `pv_lor`
  equations; the instrument's terms and each phase's size and strain keep their own names. The written job is checked by
  its statements and equations. rietx's engine checks the profile laws on a model of its own, and neither it nor TOPAS
  has calculated the written job; the notes say so. TOPAS's `Specimen_Displacement` moves a line by cos θ and edi's
  sample displacement by cos 2θ, so a displacement is refused, as a transparency is.
- **MAUD** (`project.par`, with the points inside). The file is the analysis MAUD 3.06 saves: nested objects, a free
  value with its error in brackets, and a tied value bound with `#equalTo`. MAUD holds one scale for a phase, so one
  pattern is written. The scale is edi's times V²/4 for a cell volume V, as MAUD calculates it in the Bragg-Brentano
  geometry the file names (the importer refuses any other geometry, whose intensity no single scale can give); a
  Lorentzian 1/cos θ width L becomes the crystallite size 2λ·180/(π^1.5 L), and a Gaussian strain width the microstrain.
  The importer (ADR-0142) uses the same two laws from one header, `maud_laws.hpp`. Fixed line segments become MAUD's
  polynomial, of at most 24 terms, when it stays within 0.5 σ rms and 3 σ at every point. MAUD itself, run without a
  window, reads the file and calculates its profile; a refinement in MAUD has not been run.
- **Jana2020** (`project.m50`, `.m40`, `.m41`, `.m90`). One phase and one constant-wavelength neutron pattern, in the
  records and columns of the jobs in Jana's own Cookbook. The background is Jana's Legendre series, changed from edi's
  Chebyshev one by the code the importer uses the other way (`jana_laws.hpp`). Jana keeps symmetry's ties itself, so
  only the independent value is marked free; of the project's own ties only an equal Uiso is written. No source gives
  the relation of Jana's scale to edi's, so the scale is written as 1 and free, and a fixed scale or a fixed export is
  refused. A value fills Jana's 9 columns; a coefficient that cannot be held there to 1e-6 of itself is refused by name.
  A background term is written as 0 only where the project's own terms cancel to rounding, and the notes name it.
  The `.m50` names a setting by its symbol without spaces, monoclinic ones in the short form (`P21/n`). Only a setting
  whose symbol GSAS-II's Jana reader turns into the same operators is written: not rhombohedral axes, origin 1 of a
  group with two origins, or a monoclinic unique axis other than b. The structure is read back with that reader. No
  program has calculated the job, and the notes say so.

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
