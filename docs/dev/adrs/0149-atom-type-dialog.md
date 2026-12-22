# 0149. The Atom type dialog

- **Status:** Accepted
- **Date:** 2026-12-22
- **Implementation:** ✅ Implemented
- **Priority:** Medium

## Context

A site's type was a list of every type the linked experiments' scattering tables hold, with a search field: some
three hundred entries for a neutron experiment, isotopes among elements, with nothing that said what an isotope
scatters or how much of the natural element it is. The owner asked for a picker instead (edi #490, 2026-12-20): the
periodic table, and beside it the isotopes of the chosen element with their abundances and scattering values.

## Decision

1. **One dialog in place of the list.** The Type cell of the atom sites table shows the type with its element icon and
   opens the Atom type dialog on a click (`AtomTypeDialog`). The list is gone. A type the structure is read with but no
   table holds is shown as it is, as before.
2. **The periodic table at the left, under a search field.** The 118 elements on the 18-column table IUPAC publishes,
   the lanthanides and actinides on two rows below it (`data/isotopes/periodic_table.tsv`). A tile shows the symbol,
   the atomic number at its top left and, when the table holds more than one, the number of types of the element at
   its bottom right. A tile of an element no linked table holds a value for is disabled; the chosen tile is filled
   with the accent colour. Typing dims every tile whose symbol and name do not start with the text.
3. **The isotopes at the right.** A small chosen tile and the element's name sit level with the search field; under
   them a numbered table whose header lines up with the first row of tiles: Isotope, Abundance %, b_c (fm), σ_inc
   (barn) and σ_abs (barn). The natural mixture comes first and then the isotopes by mass number, as the linked
   neutron experiments' table holds them (the first neutron experiment's source, else the default; crysta's
   `neutron_table_rows`). An absorber's b_c is complex. The abundances are IUPAC's, as `periodictable` 2.1.0 carries
   them (`data/isotopes/abundances.tsv`, its provenance beside it); the scattering values never come from there. A
   structure linked to X-ray experiments alone lists the element's ions instead, without values.
4. **Typing an isotope.** A typed isotope, `57Fe`, highlights its row, and Enter takes it; Enter with one element
   left takes that element's natural mixture. A click on a tile chooses the element and its natural mixture; a click
   on a row chooses the row; OK, Enter or a double click sets the site's type. Cancel changes nothing.
5. **The footer.** OK is rightmost with Cancel at its left (ADR-0017 §22).

## Consequences

The type's provenance is visible where it is chosen: a user sees that `57Fe` scatters with 2.30 fm against the
natural 9.45 fm, and that it is 2.1 % of natural iron. The periodic table and the abundances are two small bundled
tables; crysta gained a reader of a source's whole table. The list's search by any part of a name is gone with it.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Keep the list, add the values as tooltips | Rejected by the owner: a list of three hundred entries is not a way to choose an element. |
| Load the abundances from the scattering table | Rejected: crysta's tables hold scattering values with their sources; abundances are another quantity with its own source. |
