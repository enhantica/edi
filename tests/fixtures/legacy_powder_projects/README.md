# Powder project inputs

The test inputs in this directory are small, offline models. The eight observation
rows were made for these cases. They use deliberately different counts and standard
uncertainties to exercise each format's error convention.

## GSAS

`one.exp` and `two.exp` were adapted from the [GSAS-II laboratory fluoroapatite
tutorial](https://advancedphotonsource.github.io/GSAS-II-tutorials/LabData/data/).
The first phase retains the tutorial structure. The second uses a different cell
and a signed `LNCN` shift ratio with the first. The projects use a short synthetic
FXYE data block, a type-3 profile and a nonzero angular zero. `lab.prm` uses that
same profile and zero. The tutorial licence is in `gsas/LICENSE`.

`one.txt` and `two.txt` are listings produced by
[EXPGUI's readexp.tcl](https://subversion.xray.aps.anl.gov/EXPGUI/trunk/readexp.tcl).
The Tcl driver uses the phase, atom, histogram and constraint accessors used by the
EXPGUI panels. From this directory, regenerate a listing with:

```sh
EXPGUI_READEXP=/path/to/expgui/readexp.tcl tclsh gsas/listing.tcl gsas/two.exp
```

Record layouts were checked against EXPGUI and the
[GSAS-II phase importer](https://gsas-ii.readthedocs.io/en/latest/imports.html).
See the [GSAS/EXPGUI constraints guide](https://subversion.xray.aps.anl.gov/EXPGUI/trunk/doc/expgui6.html)
for the signed shift convention. The fluoroapatite example in the
[GSAS Training Manual](https://manuals.plus/m/4d64202272c7e5e5ccdf5f53ce1a7475d827e0b7425b2fdbf5074c19cbce0fd4)
(p. 79) gives the first calcium site's exact x and y fractions as 1/3 and 2/3.

## MAUD

The instrument object in `maud/one.par` and `maud/two.par` comes from
[MAUD's alzrc example](https://github.com/luttero/maud), distributed under
the licence in `maud/LICENSE`. `lab.par` expresses its two radiation lines
in a loop for the standalone instrument reader. The structures, tie and
observations are hand-written. The syntax follows MAUD's object markers,
`Parameter.writeParameter` and `DiffrDataFile`. The latter writes inverse standard
uncertainties under the intensity sigma tag.

`maud/one.txt` and `maud/two.txt` list the values read by MAUD 2.99997.
`MaudListing.java` reads each project with MAUD's own classes and prints the
structure, parameter flags, relation, radiation lines and measured profile.
Compile it with the MAUD release's JDK and its non-hidden JAR files in the
classpath, then run `MaudListing /path/to/one.par` from the MAUD directory.
Strip the `MODEL|` prefix and keep those lines in the listing.

## TOPAS

The hand-written INP models follow Coelho's
[TOPAS Technical Reference](https://topas.awh.durham.ac.uk/lib/exe/fetch.php?media=technical_reference.pdf)
and Durham's [TiO2 example](https://topas.webspace.durham.ac.uk/tutorial_tio2riet/).
The TOPAS input calls standard macros without distributing their definitions.
The shared coordinate is a TOPAS named parameter. The `Out_CIF_STR` directives
allow the two phases to be exported separately for comparison.

## Jana

The hand-written Jana2020 job follows the [Jana documentation](https://crysa.fzu.cz/jana/public/about-jana),
the [Jana2006 Cookbook](https://jana.fzu.cz/workshops/Jana2006%20Cookbook.pdf)
and the [GSAS-II Jana phase importer](https://gsas-ii.readthedocs.io/en/latest/imports.html).
Its `.m40` holds isotropic displacements in Å², the `.m41` carries powder profile
values and cell flags, and the `.m90` supplies the observations and radiation
metadata. The Cookbook documents multiphase powder jobs. A licensed multiphase
Jana2020 export and matching listing are still needed to check that case.
The [Cookbook's restriction example](https://jana.fzu.cz/workshops/Jana2006%20Cookbook.pdf#page=639)
uses code 12 to share ADPs with coordinates and occupancies independent (pp. 639, 647 and 699).

The synthetic job omits the explicit polarization settings from its original
`.m90` header (`lpfactor 2 monangle 13.2881 perfmono 0.5`). The
[Cookbook](https://jana.fzu.cz/workshops/Jana2006%20Cookbook.pdf#page=72)
illustrates parallel setting and monochromator perfectness, and its
[CaTeO3 project files](https://jana.fzu.cz/workshops/cookbook.zip) demonstrate
the corresponding header fields. Neither source gives the correction formula.
A separate case restores the original settings and requires a diagnostic
that names `lpfactor 2`.

The hand-written material is under this repository's licence. For TOPAS and Jana, the expected values come from the inputs and documented conventions.
Same-model listings from those two programs are still needed.
