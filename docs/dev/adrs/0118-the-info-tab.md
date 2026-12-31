# 0118. The Info tab

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** ✅ Implemented
- **Priority:** High

Amends [ADR-0017](0017-app-gui-design.md) §2 (the sidebar tabs and the tab titles) and §3 (the groups' order and folding).

## Context

Main and Extra mixed what a user sets with what the program writes: the symmetry operators and the atoms in the cell
sat beside the scattering lengths on Structure's Extra, the measured data and the reflections beside the absorption on
Experiment's Extra, the fit's start values beside the minimizer on Analysis. The Text tab already draws the line: its
Editable view leaves out the output categories, the program-set metadata and the block's fixed categories, and its
Everything view shows them. The sidebar did not follow it.

## Decision

1. **A sixth sidebar tab, Info, between Extra and Text.** The order is Main, Extra, Info, Text, Tools, Settings, on
   every page, as every page shows all its tabs. An Info tab with no groups uses the same feedback invitation
   as the other empty tabs. When Info needs a project or dataset first, it directs the user to Main.
2. **Info holds the groups the Text tab shows under Everything and not under Editable**: the categories the
   dictionary marks output, the items the program writes, the magnetic group's derived symbols, and the input categories
   only a fit, the program or an import records (the owner, 2026-12-29): the extracted intensities, the calculator, the
   crystal and parent identities, the project's order of experiments, the parent space group, the magnetic setting
   transforms, and the instrument file with its items and its table of peak widths. `category_is_output` lists these. A
   project file in which they were edited by hand opens as before. On Project: the
   project's times and location. On Structure: Symmetry operators, Atoms in the cell, Bonds, Magnetic operators,
   Magnetic centring vectors, Moments in the cell, Magnetic group symbols. On Experiment: the measured data and a
   powder's reflections. On Analysis: the fit's start values and results, the fit quality of each experiment among
   them. On Report: the saved reports. Main and Extra no longer show them.
3. **A group with a user action stays where the action is; a group that mixes inputs and results splits** (decided
   2026-12-01). A single crystal's reflections keep their include and exclude control on Extra, with no copy on Info.
   Bond settings keep their cutoffs on Extra, and the bonds they give are a group of their own on Info, Bonds. Linked
   structures keep the weight fraction beside each scale on Main: a derived value read beside the input it follows.
4. **Info shows values, not inputs.** A value on Info is text in the read-only role ([ADR-0140](0140-text-roles.md); the owner, 2026-12-12,
   replacing full contrast), selectable and copyable, with no spin
   box or edit cursor, in the same box (background and border) as an editable value (the owner, 2026-12-08; before,
   it had no box): a calculated choice or flag reads as its label or Yes and No, and a table offers a cell's value or
   its row to copy. A value CIF writes as `?` (not known) shows as an empty box. A value the program derives rather than reads, such as a magnetic
   symbol from crysta's table, is grey, and still text.
5. **The status bar keeps the summary.** Its clickable fit status is the working summary of a fit; Info holds the
   detail.
6. **Order on every tab: crystal groups first, magnetic groups after** (ADR-0017 §3), so no magnetic group sits
   between crystal ones on Main, Extra or Info.
7. **Folding.** As every tab, only the first group of a page's Main tab starts unfolded (ADR-0017 §3); every Info
   group starts folded.
8. **Tab icons.** Every tab shows an icon beside its name, one icon per concept: Main `sliders-h`, Extra
   `plus-square`, Info `info-circle`, Text `file-alt`, Tools `wrench`, Settings `cog`; in the main view Structure `cube`,
   Pattern `chart-area`, Meas vs calc `braille`, Correlations `th`, Stacked `grip-lines`, Map `th-large`, Evolution
   `chart-line`, Project `archive` and Report `clipboard-list`, as the pages' own icons in the app bar. Where a bar has no
   room for all its tabs with their names, each tab shows its icon alone and its name as the tooltip. Tutorials and
   assistants name a tab by its label.

## Consequences

- Tutorials, guides and documentation captures that open one of these groups name Info, not Extra or Main.
- The assistant's view of the interface lists Info groups with the tier `Info`.
- A category the dictionary newly marks output moves to Info with no app change.
