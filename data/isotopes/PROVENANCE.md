# Isotopic abundances

`abundances.tsv` lists, for every element, the natural abundance in percent of each isotope that has one, as the
IUPAC Commission on Isotopic Abundances and Atomic Weights (CIAAW) gives it and as `periodictable` 2.1.0 carries it
(its `mass` module cites the CIAAW table; where CIAAW gives an interval, the table holds the representative value).
Written on 2026-12-22 with:

```python
import periodictable

for element in periodictable.elements:
    for a in sorted(element.isotopes):
        abundance = element[a].abundance  # percent, 0 for an isotope with no natural abundance
```

The app's Atom type dialog shows these beside the scattering values of the experiment's neutron table (edi ADR-0149).
Scattering values never come from here.

# Periodic table layout

`periodic_table.tsv` places the 118 elements on the 18-column table IUPAC publishes: hydrogen and helium on row 1,
the lanthanides La to Lu and the actinides Ac to Lr on rows 8 and 9 under columns 3 to 17, hafnium and
rutherfordium under column 4. The names are `periodictable` 2.1.0's; the positions follow from the atomic number
alone (written on 2026-12-22 by the same script).
