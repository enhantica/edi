# 0118. The Info tab

- **Status:** Proposed
- **Date:** 2026-12-01
- **Implementation:** 🟡 In progress
- **Priority:** High

Amends [ADR-0017](0017-app-gui-design.md) §2 (the sidebar tabs) and §3 (the groups' order and folding).

## Context

Main and Extra mixed what a user sets with what the program writes: the symmetry operators and the atoms in the cell
sat beside the scattering lengths on Structure's Extra, the measured data and the reflections beside the absorption on
Experiment's Extra, the fit's start values beside the minimizer on Analysis. The Text tab already draws the line: its
Editable view leaves out the output categories, the program-set metadata and the block's fixed categories, and its
Everything view shows them. The sidebar did not follow it.

## Decision

1. **A sixth sidebar tab, Info, between Extra and Text.** The order is Main, Extra, Info, Text, Tools, Settings, on
   every page, as every page shows all its tabs; a page with nothing to show there says so, as the other tabs do.
2. **Info holds the groups the Text tab shows under Everything and not under Editable**: the categories the
   dictionary marks output, and the magnetic group's derived symbols. On Structure: Symmetry operators, Atoms in the
   cell, Magnetic operators, Magnetic centring vectors, Moments in the cell, Magnetic group symbols. On Experiment: the
   measured data and a powder's reflections. On Analysis: the fit's start values and results. On Report: the saved
   reports. Main and Extra no longer show them.
3. **A group with a user action stays where the action is.** A single crystal's reflections keep their include and
   exclude control on Extra. Bond settings keep the bond table they compute, and Linked structures the weight
   fraction beside each scale, until the owner rules on splitting them.
4. **Info shows values, not inputs.** A value on Info is plain text at full contrast, selectable and copyable, with no
   input frame, spin box or edit cursor.
5. **The status bar keeps the summary.** Its clickable fit status is the working summary of a fit; Info holds the
   detail.
6. **Order on every tab: crystal groups first, magnetic groups after** (ADR-0017 §3), so no magnetic group sits
   between crystal ones on Main, Extra or Info.
7. **Folding.** As every tab, only the first group of a page's Main tab starts unfolded (ADR-0017 §3); every Info
   group starts folded.

## Consequences

- Tutorials, guides and documentation captures that open one of these groups name Info, not Extra or Main.
- The assistant's view of the interface lists Info groups with the tier `Info`.
- A category the dictionary newly marks output moves to Info with no app change.
