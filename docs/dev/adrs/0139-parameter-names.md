# 0139. Parameter names

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** ✅ Implemented
- **Priority:** Medium
- **Forward constraint (binding on new features):** a new fittable parameter gets a row in `app/data/parameter_names.tsv`
  with its full name, its Analysis name and its sidebar title; QML never spells a parameter's name itself.

## Context

A parameter showed one string, the dictionary's name, in its sidebar field and in the Analysis table, and its tooltip
showed that name with the `.edi` tag (`a: _cell.length_a`). Some names were program codes (ABSCOR1, Eta0), the
microstructure terms used subscripts no reader could decode (Gₑ for the strain part), and a few groups wrote their
titles in QML. On 2026-12-11 the owner approved a table of three names for each of the 146 fittable parameters of
crysta's dictionary, with choices of their own that overrule some of its rows.

## Decision

1. **One table.** `app/data/parameter_names.tsv` has the columns uid, full, table and sidebar and is in the app's
   resources beside the label registry ([ADR-0104](0104-label-registry.md)). A row is keyed by the item's
   `category.name`, or by `category.name@variant` where a variant changes the name (an ADP's B, U or β; a doublet's
   first wavelength). A `%1` stands for the name the parameter gets from its variant or basis (U₁₁, D⊥, S₄₀₀).
2. **Three places, three names.** The tooltip shows the full name, a plain English name with the model's author where
   the parameter belongs to one model and no program code. The Analysis table shows the table name after the block,
   category and row (`ApplicationInfo::nameSegments`), and so do the pickers and the scan columns. The sidebar field
   shows the sidebar title, a kind word and a symbol (Length a, Gauss U, Size G). A table column's header takes the
   sidebar title as its long form and keeps the registry's text as its short form, so its reserved width does not
   change. Where the table's title already says the kind, the sidebar title is the symbol alone (Mx, |M|, θ in Magnetic
   moments, C₂ in Magnetic form factors): a table does not repeat its title in its columns (the owner, 2026-12-27).
3. **The dictionary stays the source of names everywhere else** ([ADR-0051](0051-names-and-numbers-from-the-dictionary.md)):
   the command lines and Python keep the dictionary names, and an item with no row shows its dictionary name and its
   `.edi` tag as before.

## Consequences

- The sidebar, the Analysis table and the tooltips read the owner's names, and a rename is one row.
- The table copies the owner's choices, not crysta's dictionary; a new fittable item without a row shows its
  dictionary name until a row is added. `tools/checks/parameter_names.py` refuses a fittable item with no row and a
  row with a program code.
- Column headers may now show a longer title where the column is wide enough.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| The names in crysta's dictionary | Rejected for now: the command lines keep the dictionary names, and these names are the app's |
| More columns in `labels.tsv` | Rejected: its long column copies the dictionary by rule (ADR-0104), and three names do not fit long/short |
| Names written in each group's QML | Rejected: the same parameter shows in several places, and the Analysis table is built in C++ |
