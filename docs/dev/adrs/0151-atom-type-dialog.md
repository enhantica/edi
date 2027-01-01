# 0151. The Atom type dialog

- **Status:** Accepted
- **Date:** 2026-12-22
- **Implementation:** ✅ Implemented
- **Priority:** Medium
- **Forward constraint (binding on new features):** a site's atom type is chosen in this one dialog, which offers only
  the types every linked experiment computes with; scattering values come from the table the structure reads, never from
  the file of abundances.

## Context

A site's type was a list of every type the linked experiments' scattering tables hold, with a search field: some
three hundred entries for a neutron experiment, isotopes among elements, with nothing that said what an isotope
scatters or how much of the natural element it is. The owner asked for a picker instead (edi #490, 2026-12-20): the
periodic table, and beside it the isotopes of the chosen element with their abundances and scattering values.

## Decision

1. **One dialog in place of the list.** The Type cell of the atom sites table is a selector: the type with its element
   icon and the arrow of every selector, which opens the Atom type dialog (`AtomTypeDialog`). A type that is only shown
   has no arrow. The list is gone. A type the structure is read with but no
   table holds is shown as it is, as before.
   The dialog belongs to the atom it was opened for, not to a row number: the type goes to that atom after others are
   removed, moved or renamed. It closes without writing when the atom's row is gone, also when Undo makes the rows
   anew, or when another structure is shown. Every window opened from a table row holds its row this way
   (`RowTableModel::keptRow`) and never looks for it by name, or holds the row's object itself.
2. **The periodic table at the left, under a search field.** The 118 elements on the 18-column table IUPAC publishes,
   the lanthanides and actinides on two rows below it (`data/isotopes/periodic_table.tsv`). A tile shows the symbol,
   the atomic number at its top left and, when the table holds more than the element itself, how many more types at its
   top right (`+4`). Both are placed by the ink of their digits, as far from the top as from the side. A tile is tinted
   by its element family (`family` in the same file) at 30 % of the family's colour, with a legend of the ten families
   over the transition metals; the colours were picked by the owner from pictures and keep neighbouring families apart
   for a colour-blind reader. A tile of an element no linked table holds a value for has no tint and is disabled; the
   chosen tile is filled with the accent colour. Typing dims every tile whose symbol and name do not start with the text.
   A tile is never narrower than its symbol or its numbers need. One tooltip, the element's name, serves all tiles.
3. **The isotopes at the right, at every window width.** A small chosen tile and the element's name sit level with the
   search field; under them a numbered table whose header and rows line up with the rows of tiles: Isotope, Abundance,
   b_c, σ_inc and σ_abs, the units after a comma. A name has the element's icon and its mass number raised, and the
   mixture is called natural. In a narrower window the tiles get narrower first, then the table scrolls sideways in its
   frame; a window too narrow for a name with its abundance scrolls the whole dialog. The table has one height for every
   element. Another element changes its rows in place, adds or removes only the difference, and moves the scroll to the
   top and the marker to its row in the same step, without a fade. Each column is as wide as its widest text over all elements, so the dialog is as wide as the two
   parts and keeps its width from element to element. The rows are the types of the element a site may take, by the rule the Type cell already
   applied to a typed type (`edi::atom_type_computes`: every experiment linking the structure computes with it, the
   structure's own lengths included), so a type one of two linked sources lacks is not offered: the natural mixture
   first, the isotopes by mass number, then the ions. The numbers are those of the one neutron table the structure
   reads — its own declared lengths when a neutron experiment selects no source, else the first linked neutron
   experiment's source, else the default table for an unlinked structure (crysta's `neutron_table_rows`) — and the
   help of the b_c column's title says which one it is, with its publication in full, and where it is changed
   (Experiment, Extra, Scattering source, or Structure, Extra, Scattering lengths for the structure's own); no line over
   or under the table names it (the owner, 2026-12-27); a type that table has no number for (an ion, a length the
   structure does not declare) shows none. Every length is a published one: an absorber's b_c is complex where Sears
   (1992) publishes it so, and its published real part alone otherwise, never with an imaginary part worked out from
   σ_abs. It shows the decimals the table gives it, two at least; an imaginary part
   that rounds to 0.00 is left out. A row whose numbers are not all from the named table names their publications in its b_c's tooltip. The abundances are IUPAC's, as
   `periodictable` 2.1.0 carries them (`data/isotopes/abundances.tsv`, its provenance beside it); the scattering
   values never come from there. A structure linked to X-ray experiments alone lists the element and its ions,
   without values.
4. **Typing a type.** Enter takes the type the text is in full, in any case of letters and whatever element the table
   shows. A text that is exactly one element's symbol takes that element's natural mixture, whatever other symbols or
   names it begins: `Ce` takes cerium although cesium begins so too, and `C` takes carbon. A typed isotope, `57Fe` or
   `57fe`, highlights its row, and Enter takes it (`7li` chooses lithium and takes 7Li), as it takes a typed ion. With
   X-rays, where an isotope has its element's form factor and no row, `13C` is taken as typed. A mass number the
   structure cannot compute with takes nothing, never the natural mixture. Any other text takes an element's natural
   mixture when it leaves that element alone. Deuterium is one row, D, whichever of its two spellings (D, 2H; ADR-0067 §8) is typed or the site has; a
   site opened as 2H keeps that spelling when the choice stays on deuterium. A click on a tile chooses the element and its natural mixture; a click
   on a row, Enter after a typed type or a double click on a tile sets the site's type. Cancel changes nothing.
5. **The footer.** Cancel alone: a click on a row takes it, so there is nothing to confirm.

## Consequences

The type's provenance is visible where it is chosen: a user sees that `57Fe` scatters with 2.30 fm against the
natural 9.45 fm, and that it is 2.1 % of natural iron. The periodic table and the abundances are two small bundled
tables; crysta gained a reader of a source's whole table. The list's search by any part of a name is gone with it.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Keep the list, add the values as tooltips | Rejected by the owner: a list of three hundred entries is not a way to choose an element. |
| Load the abundances from the scattering table | Rejected: crysta's tables hold scattering values with their sources; abundances are another quantity with its own source. |
