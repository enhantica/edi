# 0142. Projects from GSAS, MAUD, TOPAS and Jana2020

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** 🟡 GSAS `.EXP` in `core/src/gsas_exp_project.cpp`, MAUD `.par` in `core/src/maud_project.cpp`, TOPAS
  `.inp` in `core/src/topas_project.cpp`, Jana in `core/src/jana_project.cpp` (its
  polarisation, background and scale are open, item 7)
- **Priority:** High
- **Forward constraint (binding on new features):** each importer goes through ADR-0098's shared steps and reads what
  edi already reads with the reader that reads it: instrument records with the instrument file readers (ADR-0129), data
  files with the measured-data readers (ADR-0136, ADR-0141). What edi cannot hold is refused by name, never dropped.

## Context

Users of GSAS, MAUD, TOPAS and Jana2020 want to open their refinements in edi, as FullProf, GSAS-II and cryspy users
already can (ADR-0096, ADR-0097, ADR-0098). Each program keeps a project differently, but most of what a project holds
has a reader in edi already: a GSAS histogram's instrument records are a GSAS `.prm`'s under another key, and its data
file is a GSAS data file.

## Decision

Each importer keeps every measured point and marks the ones its program does not fit. It decides that point by point,
by the program's own rule for each limit, and writes each run of unfitted points as one excluded region whose bounds
lie halfway to the fitted neighbours. A bound on a measured point then never depends on how edi treats an interval's
ends, and the fitted points are the same after a save and reopen.

### GSAS `.EXP`

The sources are the GSAS manual (Larson and Von Dreele, LAUR 86-748, the EXP record list and the profile and background
functions) and EXPGUI's `readexp.tcl`, which reads each record and flag in the columns used here.

1. **File.** Records of 80 columns keyed by their first 12. A file with no `     VERSION` record is not a GSAS project;
   version 6 is read and any other is refused. A key given twice is refused. The records end with a line end, or,
   as GSAS for Unix wrote them until April 2001, follow each other without one; a `.prm` is read in both forms too.
   Without line ends only the keys show where a record starts, so a record that does not start with a key of the
   manual or with `CIF` is refused, and so is a file without GSAS's last record. With line ends, text past column 80
   of an `.EXP` is refused, and a line of another length among full ones gives a warning.
2. **Phases.** Phase type 1 (nuclear) is read. Magnetic, macromolecular and Pawley phases are refused by name. Each
   phase gives a structure: its name, cell, space group and atoms. The space group symbol is GSAS's spaced one; a
   centrosymmetric group has its origin on the centre of inversion, as the manual says and as FullProf's bare symbols
   do, so both use one resolver. It reads the older cubic symbols too, whose plain `3` after a plane means `-3`
   (`I a 3 d`).
3. **Atoms.** Type, position, the occupancy as written (chemical) and Uiso or six Uij in Å². `CA+2` becomes `Ca2+`, and
   a project with no X-ray histogram keeps the element alone, as the GSAS-II import does. The `X`, `F` and `U` flags
   free the positions, the occupancy and the displacements; a parameter the symmetry ties is not freed.
4. **Histograms.** Types `PXC`, `PNC` and `PNT` that the refinement uses. Another type, or a histogram marked not used,
   is refused by name. One marked `R` was read in but not yet prepared for a refinement (`POWPREF`); it is read, and
   its range `TRNGE`, not written yet, is that of the points left by the excluded regions.
5. **Instrument and profile.** A histogram's `HST` records and one phase's `HAP` profile are given the keys a `.prm`
   gives them, each on its own line of the project, and read by the `.prm` reader. So a refusal names the project's
   line, and both files keep one reader. GSAS moves a peak by `Ss cos θ + Ts sin 2θ` the other way (centidegrees). In a
   project `trns` is the sample's transparency, `−trns / 100` in edi. A displacement `shft` is refused when it is
   refined or not zero: edi's displacement moves a peak by cos 2θ, not cos θ. Each refinement flag frees the term it
   belongs to; a refined term edi has no place for is refused. A second wavelength with no `KRATIO` has the ratio 0.5
   GSAS assumes. CW profile function 1, a Gaussian, is read when its asymmetry terms `asym`, `F1` and `F2` are zero and
   fixed.
6. **Phases with their own profile.** The first phase's profile is the experiment's. GSAS flags each phase's terms on
   their own, so another phase's term follows the experiment's only when both are fixed at one value; otherwise the
   phase keeps its value fixed on its link, as FullProf's import does, even when it starts equal. A term that phase
   refines, or its own differing sample shifts, is refused.
7. **Scale.** GSAS's histogram scale times the phase fraction, over the cell volume and over 100 at constant wavelength,
   as the GSAS-II import converts it (ADR-0097). edi's phase scale has no volume of its own, so the volume stays in the
   relations: a refined histogram scale leaves the first phase's scale free and makes each other phase's follow it as
   `first × c × V_first / V`, and a fixed phase scale whose cell is refined follows it as `c / V`, each c keeping the
   starting value and V written from the cell's own values. A cell then changes its phase's intensity as GSAS's does.
   A histogram scale refined with a phase fraction is refused: edi has one scale per phase.
8. **Background.** Function 1 (Chebyshev over the refined range `TRNGE`) is edi's Chebyshev background. Functions 7 and
   8, straight lines between points equally spaced in x or in 1/x over the same range, are edi's line segments at those
   points. Functions 2, 4, 5 and 6 have no edi form and are refused by name, unless all terms but the
   first, a constant, are zero: that is a Chebyshev series of as many terms, and a warning says so.
9. **Data.** `HFIL` names a GSAS data file and `BANK` its bank; the file is looked for beside the project by its name
   alone, the case ignored, as FullProf's companions are, and read by the GSAS data reader. A missing file is refused
   by name. An excluded region (`EXC`) drops the points from its start to its end, both included; one starting at the
   last point and running past the scan drops that point.
   GSAS divides the counts by the incident spectrum it fitted to a vanadium run, so the import does too: functions 1 to
   5 of the manual, their uncertainty added to each point's, and no point outside the function's range.
   GSAS takes a time of flight for the start of its bin even in a file that holds the centres (ADR-0136), and refines
   its calibration on points half a bin late. Its `TRNGE` shows that, and such a histogram is refused.
10. **Atom constraints.** An `LNCN` constraint refines the shifts of atom positions, occupancies or Uiso, in one phase
    or across phases, together, each by its own factor. It becomes edi relations through the step FullProf's shared
    codewords use, now in the shared import code: the first term stays free and each other follows it by the ratio of
    the factors. A constraint on a parameter GSAS does not refine, or on another parameter, is refused.
11. **Refused by name.** Equivalence constraints (`LEQV`), an incident spectrum measured point by point, absorption,
    powder extinction, radiation damage, fixed background points, diffuse scattering, a zone restriction,
    spherical-harmonic texture, March-Dollase texture along more than one axis or in a time-of-flight histogram, and a
    refined wavelength.
12. **March-Dollase.** One axis per phase becomes the phase's preferred orientation, with its ratio and refinement flag.
13. **f' and f'' of X-rays.** GSAS holds them in the project: its table's for the tube that `IRAD` names, or the user's
    own (`FFANS`) where `IRAD` is 0. EDI takes them from its own table at the wavelength and holds none of the user's.
    The user's own are refused by name from 1 % of an atom's intensity at zero angle on, and below that a note says
    that EDI's replace them (ADR-0096). A refined one is refused. GSAS's table and records left at 0 load, with a
    warning that names the largest difference from 1 % at the pattern's highest angle on.

### MAUD `.par`

The sources are MAUD's own Java code (BSD-3): `Parameter` for free values and ties, `Sample` and `Instrument` for the
intensity, `SizeStrainDelf` for size and strain, `DataFileSet` for the background and `DiffrDataFile` for the stored
points.

1. **File.** One walk of MAUD's object markers serves the instrument reader (ADR-0129) and this importer: every object
   keeps its parent and its own items. A block without an instrument is kept, since an analysis writes its phases after
   its `data_phase_` blocks. Each data set's instrument is the bank the instrument reader gives it. The custom objects
   MAUD saves with a data file's results (texture and structure factors) are skipped, all but its measured points; a
   refined value's uncertainty, written as a whole number in parentheses, is dropped.
2. **Phases.** Each object with `_pd_phase_name`: its cell, its space group and its atoms. A bare symbol is the first
   setting in the International Tables, as MAUD lists it; `:1`, `:2`, `:H` and `:R` name the setting.
3. **Atoms.** One scatterer per site, its type, position, Biso and the occupancy times the scatterer's share. A
   nonzero anisotropic B, a refined share or several scatterers on one site is refused by name.
4. **Free values and ties.** A value written `v(e)` is free. `#ref<n>` names a value and `#equalTo c + r * #ref<n>`
   makes another follow it: the follower starts at `c + r × leader` and becomes a relation through the shared step of
   GSAS's item 10. The tie holds in MAUD's units, so a value edi holds converted (an occupancy times its scatterer
   share, a phase scale) carries its factor into the relation's offset and slope. A tied phase scale whose factor
   moves with refined values (the cell, the quantity, the incident intensity) is refused; a cell value that follows a
   refined one counts as refined. A phase scale held in several data sets follows its leader in each, the leader
   being its first data set's. Another `#equalTo` and a `#boundEquation` are refused.
5. **Scale.** MAUD's intensity is the incident intensity times the phase scale times the layer's phase quantity over
   V²/4 for the cell volume V (`Sample`, `Instrument`), so that product is edi's phase scale. The 4 is MAUD's
   Bragg-Brentano factor, which holds neither the ½ of the polarisation nor that of the Lorentz factor, measured by
   running MAUD 3.06. Its other geometries' intensities differ from edi's with the angle, which no
   scale can hold, so a data set with one of them, or with none named, is refused. As with
   GSAS's histogram scale (item 7), the volume stays in the relations, squared: a refined incident intensity makes every
   other phase's scale follow the first's as `first × c × (V_first / V)²`, and a fixed phase scale whose cell moves follows it as
   `c / V²`. A cell moves when one of its values is refined or follows another. An incident intensity refined with a
   phase quantity is refused.
   A sample of several layers is refused. A refined phase scale or quantity is one value however many data sets MAUD
   fits, so each data set's scale follows the first in proportion to its incident intensity. An incident intensity or
   a quantity bound to another value is refused by name, since the scale holds it at its starting value. MAUD refines
   every computed data set in one fit, so an analysis of several is a joint fit.
6. **Size and strain.** The isotropic Delft model gives a Lorentzian integral breadth d²/D and a Gaussian one
   2 √(π/2) ε d. MAUD turns the first into a half width with √π, not π, so its full
   width is 2λ·180/(π^1.5 D) degrees over cos θ; the second is edi's microstrain √(8 ln 2) ε. A refined size or
   strain is one value in every data set, each row following the first; a size refined across data sets whose
   wavelengths make edi's values differ is refused.
7. **Background.** MAUD's polynomial Σ aₖ (2θ − zero)ᵏ, on the angle its offset has corrected
   (`DataFileSet.computeBackground`),
   becomes edi's polynomial about the middle of the data, each term the sum of MAUD's terms by the binomial theorem.
   Refining all its terms spans the same curves; refining only some is refused. MAUD's Chebyshev background on the raw
   2θ and the interpolated background are refused, and so are the terms MAUD adds to the polynomial
   when they are not zero or are refined: the data set's in χ, η and tilt, the data file's own polynomial, and the
   peaks of either, each an object of its own.
   A data file taken as background is refused. A fixed background that is not level moves with a refined zero in MAUD
   and not in edi, which a warning says.
8. **Data.** The points MAUD fitted, stored in the analysis; `_pd_meas_intensity_sigma` holds the weight 1/σ. Every
   point is kept. MAUD chooses the fitted points on its calibrated axis, the stored angle less the constant 2θ
   correction read as edi's zero, whichever calibration holds it: `AngularDisalignment` adds its offset and 'no ang'
   subtracts the Instrument's (`Calibration`, `Instrument.getCorrectedCoordinate`). A data file's own 2θ shift, added
   before the calibration (`getXDataForCalibration`), is refused by name. The data set's range (`DataFileSet`; 0 to 0
   is the whole pattern) starts at the first point at or above its minimum and stops before the last point at or
   below its maximum (`getMinIndexforValue`, `getMaxIndexforValue`), and its `Region` objects drop the points strictly
   inside them (`DiffrDataFile.getWeight`). An analysis saved without its points is refused.
9. **Refused by name.** A sample displacement of the sample, the data set or the data file that is not zero or is
   refined (in Bragg-Brentano geometry MAUD moves a line by cos θ and sin θ, edi's displacement by cos 2θ), texture,
   planar defects, antiphase boundaries, magnetic and residual stress models,
   microabsorption, a force field, an intensity calibration, d-spacing and energy-dispersive data, and for now any
   radiation but X-rays.
10. **Layer absorption.** MAUD multiplies every line by 1 − exp(−2tm/sin θ), t the layer's thickness over 1e7 Å and m
    the sample's mass absorption in cm²/g (`Sample.getLayerAbsorption_new`). edi has no such factor. A warning names
    the layer when the factor is off 1 by more than 0.1 % at the highest measured angle. m is taken from f''
    with a least value for the scattered part, so it errs on the side of a warning.

### TOPAS `.inp`

The source is the TOPAS Technical Reference (Coelho): the keywords, the macro list of section 19 and the peak types of
section 5.2. No edi code read TOPAS's language, so it has its own small reader.

1. **File.** Comments (`'` and `/* */`) are skipped. A preprocessor line (`#include`, `#define`, `#ifdef`) is refused:
   it is expanded in TOPAS first. Any keyword or macro outside the list below is refused by name. Results and output
   (`r_wp`, `gof`, `Out_*`, `Create_*`) are passed over.
2. **Values.** `@` or a name refines a value; `!name` or a bare number keeps it. One name in several places is one value:
   the first place leads and the others follow it through the shared step of GSAS's item 10. Every place a value can
   be read from is in the name table: positions, occupancies, B, the cell, the phase scale, the TCHZ widths, the zero,
   sizes and strains. edi holds some of them converted, so a name keeps one TOPAS value through each place's factor (the
   scale is four times TOPAS's); a size or strain shares a name only with places converted the same way, and otherwise
   the name is refused. A value given by an equation is
   refused. Limits (`min`, `max`) are dropped: edi's limits are its own.
3. **One pattern.** One `xdd` file, found beside the input by its name and read by the measured-data readers. Its
   `str` phases, each with `phase_name`, `space_group` (resolved as MAUD's), the cell or `Cubic`, `Tetragonal` and
   `Hexagonal`, and `site` lines with one atom type, `x y z occ beq`. Several patterns, `hkl_Is`, `xo_Is` and `d_Is`
   phases are refused.
4. **Emission profile.** `lam` with one or two `la lo` lines: the line with the largest area is the wavelength and the
   other area over it the ratio. Line widths (`lh`, `lg`) are refused, and so are the Cu macros that carry them.
5. **Profile.** `TCHZ_Peak_Type(pku, u, pkv, v, pkw, w, pkz, z, pkx, x, pky, y)`, in the order `topas.inc` takes and
   TOPAS files write: FWHM_G² = U tan²θ + V tanθ + W + Z/cos²θ and FWHM_L = X tanθ + Y/cosθ in degrees, edi's TCH
   widths. A nonzero Z is refused. A second phase uses the pattern's width only when it names the same parameter or
   both are fixed at one value; a fixed width of its own stays fixed on its link even when it starts equal, and a
   refined one of its own is refused.
6. **Corrections.** `Zero_Error` is edi's zero. `Specimen_Displacement` moves a peak by −2 c cosθ / Rs radians. edi's
   displacement follows cos 2θ, so one that is not zero, or is refined, is refused by name. `LP_Factor(c)` is
   (1 + cos²c cos²2θ) / (sin²θ cosθ); edi's factor with K = 1/2 and monochromator angle c is a quarter of it, so the
   phase scale is four times TOPAS's `scale`. A file without `LP_Factor` is refused: TOPAS then applies no
   Lorentz-polarisation and edi always does.
7. **Size and strain.** `CS_L` and `CS_G` in nm, FWHM 0.1 λ/(c cosθ) radians, are edi's isotropic size c/1000 µm,
   Lorentzian or Gaussian; `Strain_L` and `Strain_G`, FWHM c tanθ in degrees, are edi's microstrain c π/360 × 10⁶.
8. **Background and range.** `bkg` is a Chebyshev series. The Reference does not state its range, so it is taken over the
   fitted range, `start_X` to `finish_X` or the data's. TOPAS fits the points from `start_X` to `finish_X`, both
   included, less those an `exclude` range covers, its ends included.

### Jana2006 and Jana2020 jobs

A job is four files with one stem; opening the `.m50`, `.m40` or `.m41` finds the others beside it. The record layouts
follow GSAS-II's Jana phase reader (the `.m50` cell, symmetry and atom types, the `.m40` atom columns) and the files Jana
writes. The meanings come from the Jana2006 Cookbook and M. Dušek's Jana powder notes (*Le Bail and Rietveld
refinement*, Uberlândia).

1. **Versions.** `Version Jana2006` and `Version Jana2020`. A job without the line (Jana2000, B and β units) is
   refused. Modulated, composite, magnetic, multiphase and Le Bail (`dolebail`) jobs are refused, and so are molecules,
   ADP orders above 2 and atoms with modulation, anharmonic or multipole lines.
2. **Structure.** The space group is the table setting of the `.m50`'s symbol and number whose operations are the ones
   in its `symmetry` and `lattice` lines, in any order and spelling. The symbol alone does not say which origin or
   axis a job uses, and its coordinates belong to its operations. A job whose operations no setting has is refused,
   and so is one without `symmetry` lines whose symbol names several settings. Where the symbol names another setting
   than the lines, a note says so. Each `.m40` atom has a type from the
   `.m50` list, x y z, `ai` and Uiso or six Uij in Å². `ai` is the occupancy reduced by the site's multiplicity (the
   Cookbook halves it on a mirror plane), so the occupancy is `ai` times the general over the site multiplicity. The
   refine keys (a 1 refines) sit from column 61 of the atom line, or ahead of the ADP keys on the next line. The
   `.m41` cell, with its keys, replaces the `.m50` one.
3. **Profile.** Pseudo-Voigt (`proffun 3`), with GU GV GW as Gaussian variances in 0.0001 deg² and LX (1/cos θ) and LY
   (tan θ) in 0.01 deg: GSAS's terms, converted by the GSAS `.prm` reader's step. P, LXe, LYe, asymmetry, anisotropic
   strain, roughness and the focusing corrections are refused when not zero. So is preferred orientation, unless it is
   fixed at 1, where the March-Dollase function changes nothing; a note names the block then.
4. **Corrections.** `shift` is the zero in 0.01 deg, added to the calculated position as edi's zero is. `sycos` and
   `sysin` have no unit in the notes and are refused when not zero.
5. **Data and radiation.** The `.m90` points are 2θ, I and σ. Data imported without σ have 0 there, as the Cookbook's
   MnWO4 and CaTeO3 jobs do. Jana then uses √I, and leaves out a point whose I is 0 too: its own profile files
   (`.prf`) list √I for such points, and its listing counts the points without those. edi does the same, with a note.
   X-rays (`radtype 1`), with `kalpha1`, `kalpha2` and their ratio `kalphar`. `pwdmethod` is the measuring method in
   the order Jana's import lists them: 1 Debye-Scherrer, 2 Bragg-Brentano with a fixed divergence slit (the MnWO4 and
   CaTeO3 jobs), 3 with a variable one; 0 is not stated. edi has no correction for a variable slit, so 3 and any other
   number are refused.
6. **Restrictions.** `restric` code 2 keeps the ADPs equal and the `ai` sum fixed (the Cookbook's split atom); code
   12 keeps only the ADPs equal, with coordinates and occupancies free (Cookbook pp. 639, 647, 699). Both become the
   shared step of GSAS's item 10, and `O*` or `*` names every atom whose label starts so. Other codes, `equation`,
   `keep` and `fixed` are refused.
7. **Background.** `bckgtype 1` is a series of `bckgnum` Legendre polynomials (Cookbook p. 183), orthonormal on
   [-1, +1] with the measured 2θ interval mapped onto it (Dušek's powder notes p. 14), so term n is √((2n+1)/2) P_n.
   edi has no Legendre series, so the same polynomial is rewritten exactly as a Chebyshev series over the measured
   interval. A Chebyshev term mixes every Legendre term of its degree and above, so a job that refines some terms
   and fixes others is refused. Other background types and a manual background are refused.
8. **Not yet read.** No source reached defines the `lpfactor` codes, the monochromator's perfectness (`perfmono`)
   in the polarisation factor, or how Jana's scale enters the intensity. The beam is therefore taken as unpolarised, K
   0.5 with no monochromator, as the TOPAS and MAUD imports take a tube's, and a warning says so. It names the
   `.m50`'s `lpfactor`, `monangle` and `perfmono` as not used, and asks for a synchrotron beam's K of 0, which no
   setting read here tells. An `.m90` with `lpfactor` is refused until a source defines the codes; the scale is taken
   as written, with a warning to refine it.
9. **Settings not known.** Jana has more settings than its manuals and the Cookbook's jobs show. One that is not known
   here is named in a note and left out, so the user can check it. A known one that changes the calculated pattern,
   and a parameter block of the `.m41` that is not known and not zero, are refused. The same holds for the settings
   of an atom type, on its `atom` line or after it.
10. **f' and f'' of X-rays.** An atom type can have its own (`f'`, `f"`; Jana98 manual, table 9). EDI holds none of the
    user's: values that differ from its own table's by 1 % of an atom's intensity at zero angle are refused by name,
    and below that a note says that EDI's replace them (ADR-0096).

## What EasyDiffraction does not have

GSAS's background functions 2 (cosine series), 4, 5 and 6 (power series in Q), its point-by-point incident
spectrum, its absorption and extinction corrections, multi-axis texture and its equivalence constraints.

MAUD's texture models, planar defects, antiphase boundaries, residual stress, microabsorption, layered samples,
anisotropic size and strain, its Chebyshev background on the raw 2θ, background peaks and ties by any other expression.

TOPAS's fundamental-parameter convolutions, emission line widths, the TCHZ Z term, equations, rigid bodies,
restraints and its preprocessor.

## Consequences

A GSAS user opens an `.EXP` with its data files beside it, a MAUD user an analysis saved with its data, and a TOPAS user an input file with its pattern. A project edi cannot hold whole is refused with the record
that stops it, so nothing is lost without a word.
