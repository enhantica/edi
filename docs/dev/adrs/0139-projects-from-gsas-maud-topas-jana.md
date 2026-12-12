# 0139. Projects from GSAS, MAUD, TOPAS and Jana2020

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** 🟡 GSAS `.EXP` in `core/src/gsas_exp_project.cpp`, MAUD `.par` in `core/src/maud_project.cpp`, TOPAS
  `.inp` in `core/src/topas_project.cpp`; Jana2020 to follow
- **Priority:** High
- **Forward constraint (binding on new features):** each importer goes through ADR-0098's shared steps and reads what
  edi already reads with the reader that reads it: instrument records with the instrument file readers (ADR-0129), data
  files with the measured-data readers (ADR-0136, ADR-0138). What edi cannot hold is refused by name, never dropped.

## Context

Users of GSAS, MAUD, TOPAS and Jana2020 want to open their refinements in edi, as FullProf, GSAS-II and cryspy users
already can (ADR-0096, ADR-0097, ADR-0098). Each program keeps a project differently, but most of what a project holds
has a reader in edi already: a GSAS histogram's instrument records are a GSAS `.prm`'s under another key, and its data
file is a GSAS data file.

## Decision

### GSAS `.EXP`

The sources are the GSAS manual (Larson and Von Dreele, LAUR 86-748, the EXP record list and the profile and background
functions) and EXPGUI's `readexp.tcl`, which reads each record and flag in the columns used here.

1. **File.** Records of 80 columns keyed by their first 12. A file with no `     VERSION` record is not a GSAS project;
   version 6 is read and any other is refused. A key given twice is refused.
2. **Phases.** Phase type 1 (nuclear) is read. Magnetic, macromolecular and Pawley phases are refused by name. Each
   phase gives a structure: its name, cell, space group and atoms. The space group symbol is GSAS's spaced one; a
   centrosymmetric group has its origin on the centre of inversion, as the manual says and as FullProf's bare symbols
   do, so both use one resolver.
3. **Atoms.** Type, position, the occupancy as written (chemical) and Uiso or six Uij in Å². `CA+2` becomes `Ca2+`, and
   a project with no X-ray histogram keeps the element alone, as the GSAS-II import does. The `X`, `F` and `U` flags
   free the positions, the occupancy and the displacements; a parameter the symmetry ties is not freed.
4. **Histograms.** Types `PXC`, `PNC` and `PNT` that the refinement uses. Another type, or a histogram marked not used,
   is refused by name.
5. **Instrument and profile.** A histogram's `HST` records and one phase's `HAP` profile are given the keys a `.prm`
   gives them, each on its own line of the project, and read by the `.prm` reader. So a refusal names the project's
   line, and both files keep one reader. In a project, profile terms `trns` and `shft` are the sample's transparency and
   displacement: GSAS moves a peak by `Ss cos θ + Ts sin 2θ` the other way (centidegrees), so edi's displacement is
   `−shft / 100` and its transparency `−trns / 100`. Each refinement flag frees the term it belongs to; a refined term
   edi has no place for is refused.
6. **Phases with their own profile.** The first phase's profile is the experiment's. Another phase whose values differ
   keeps them fixed on its link, as FullProf's import does. A differing value that phase refines, or its own sample
   shifts, is refused.
7. **Scale.** GSAS's histogram scale times the phase fraction, over the cell volume and over 100 at constant wavelength,
   as the GSAS-II import converts it (ADR-0097). A refined histogram scale moves the scales of all its phases by one
   shift, each in proportion to its value, so the phases' scales share one shift as item 10's constraints do. A
   histogram scale refined with a phase fraction is refused: edi has one scale per phase.
8. **Background.** Function 1 (Chebyshev over the refined range `TRNGE`) is edi's Chebyshev background. Functions 7 and
   8, straight lines between points equally spaced in x or in 1/x over the same range, are edi's line segments at those
   points. Functions 2, 4, 5 and 6 have no edi form and are refused by name.
9. **Data.** `HFIL` names a GSAS data file and `BANK` its bank; the file is looked for beside the project by its name
   alone, the case ignored, as FullProf's companions are, and read by the GSAS data reader. A missing file is refused
   by name. The excluded regions become the experiment's.
10. **Atom constraints.** An `LNCN` constraint refines the shifts of atom positions, occupancies or Uiso, in one phase
    or across phases, together, each by its own factor. It becomes edi relations through the step FullProf's shared
    codewords use, now in the shared import code: the first term stays free and each other follows it by the ratio of
    the factors. A constraint on a parameter GSAS does not refine, or on another parameter, is refused.
11. **Refused by name.** Equivalence constraints (`LEQV`), an incident spectrum function, absorption, powder extinction,
    radiation damage, fixed background points, diffuse scattering, a zone restriction, spherical-harmonic texture,
    March-Dollase texture along more than one axis or in a time-of-flight histogram, and a refined wavelength.
12. **March-Dollase.** One axis per phase becomes the phase's preferred orientation, with its ratio and refinement flag.

### MAUD `.par`

The sources are MAUD's own Java code (BSD-3): `Parameter` for free values and ties, `Sample` and `Instrument` for the
intensity, `SizeStrainDelf` for size and strain, `DataFileSet` for the background and `DiffrDataFile` for the stored
points.

1. **File.** One walk of MAUD's object markers serves the instrument reader (ADR-0129) and this importer: every object
   keeps its parent and its own items. A block without an instrument is kept, since an analysis writes its phases after
   its `data_phase_` blocks. Each data set's instrument is the bank the instrument reader gives it.
2. **Phases.** Each object with `_pd_phase_name`: its cell, its space group and its atoms. A bare symbol is the first
   setting in the International Tables, as MAUD lists it; `:1`, `:2`, `:H` and `:R` name the setting.
3. **Atoms.** One scatterer per site, its type, position, Biso and the occupancy times the scatterer's share. A
   nonzero anisotropic B, a refined share or several scatterers on one site is refused by name.
4. **Free values and ties.** A value written `v(e)` is free. `#ref<n>` names a value and `#equalTo c + r * #ref<n>`
   makes another follow it: the follower starts at `c + r × leader` and becomes a relation through the shared step of
   GSAS's item 10. Another `#equalTo` and a `#boundEquation` are refused.
5. **Scale.** MAUD's intensity is the incident intensity times the phase scale times the layer's phase quantity over
   the cell volume squared (`Sample`, `Instrument`), so that product is edi's phase scale. A refined incident intensity
   is one shift of every phase's scale, as GSAS's histogram scale is; refined with a phase quantity it is refused.
   A sample of several layers is refused.
6. **Size and strain.** The isotropic Delft model gives a Lorentzian integral breadth d²/D and a Gaussian one
   2 √(π/2) ε d. As full widths these are edi's isotropic size πD/2 and microstrain √(8 ln 2) ε.
7. **Background.** MAUD's polynomial Σ aₖ (2θ)ᵏ becomes edi's polynomial about the middle of the data, each term the
   sum of MAUD's terms by the binomial theorem. Refining all its terms spans the same curves; refining only some is
   refused. MAUD's Chebyshev background on the raw 2θ, the interpolated background and background peaks are refused.
8. **Data.** The points MAUD fitted, stored in the analysis; `_pd_meas_intensity_sigma` holds the weight 1/σ. The
   computed range and the excluded regions become excluded regions. An analysis saved without its points is refused.
9. **Refused by name.** Texture, planar defects, antiphase boundaries, magnetic and residual stress models,
   microabsorption, a force field, an intensity calibration, d-spacing and energy-dispersive data, and for now any
   radiation but X-rays.

### TOPAS `.inp`

The source is the TOPAS Technical Reference (Coelho): the keywords, the macro list of section 19 and the peak types of
section 5.2. No edi code read TOPAS's language, so it has its own small reader.

1. **File.** Comments (`'` and `/* */`) are skipped. A preprocessor line (`#include`, `#define`, `#ifdef`) is refused:
   it is expanded in TOPAS first. Any keyword or macro outside the list below is refused by name. Results and output
   (`r_wp`, `gof`, `Out_*`, `Create_*`) are passed over.
2. **Values.** `@` or a name refines a value; `!name` or a bare number keeps it. One name in several places is one value:
   the first place leads and the others follow it through the shared step of GSAS's item 10. A value given by an
   equation is refused. Limits (`min`, `max`) are dropped: edi's limits are its own.
3. **One pattern.** One `xdd` file, found beside the input by its name and read by the measured-data readers. Its
   `str` phases, each with `phase_name`, `space_group` (resolved as MAUD's), the cell or `Cubic`, `Tetragonal` and
   `Hexagonal`, and `site` lines with one atom type, `x y z occ beq`. Several patterns, `hkl_Is`, `xo_Is` and `d_Is`
   phases are refused.
4. **Emission profile.** `lam` with one or two `la lo` lines: the line with the largest area is the wavelength and the
   other area over it the ratio. Line widths (`lh`, `lg`) are refused, and so are the Cu macros that carry them.
5. **Profile.** `TCHZ_Peak_Type(pku, u, pkv, v, pkw, w, pkz, z, pkx, x, pky, y)`, in the order `topas.inc` takes and
   TOPAS files write: FWHM_G² = U tan²θ + V tanθ + W + Z/cos²θ and FWHM_L = X tanθ + Y/cosθ in degrees, edi's TCH
   widths. A nonzero Z is refused. A second phase whose widths differ keeps them fixed on its link.
6. **Corrections.** `Zero_Error` is edi's zero. `Specimen_Displacement` moves a peak by −2 c cosθ / Rs radians, so edi's
   displacement is −(360/π) c / Rs, with Rs 217.5 mm unless given. `LP_Factor(c)` is
   (1 + cos²c cos²2θ) / (sin²θ cosθ); edi's factor with K = 1/2 and monochromator angle c is a quarter of it, so the
   phase scale is four times TOPAS's `scale`. A file without `LP_Factor` is refused: TOPAS then applies no
   Lorentz-polarisation and edi always does.
7. **Size and strain.** `CS_L` and `CS_G` in nm, FWHM 0.1 λ/(c cosθ) radians, are edi's isotropic size c/1000 µm,
   Lorentzian or Gaussian; `Strain_L` and `Strain_G`, FWHM c tanθ in degrees, are edi's microstrain c π/360 × 10⁶.
8. **Background and range.** `bkg` is a Chebyshev series. The Reference does not state its range, so it is taken over the
   fitted range, `start_X` to `finish_X` or the data's. Outside that range, and `exclude` regions, become excluded
   regions.

## What EasyDiffraction does not have

GSAS's background functions 2 (cosine series), 4, 5 and 6 (power series in Q), its incident spectrum functions, its
absorption and extinction corrections, multi-axis texture and its equivalence constraints.

MAUD's texture models, planar defects, antiphase boundaries, residual stress, microabsorption, layered samples,
anisotropic size and strain, its Chebyshev background on the raw 2θ, background peaks and ties by any other expression.

TOPAS's fundamental-parameter convolutions, emission line widths, the TCHZ Z term, equations, rigid bodies,
restraints and its preprocessor.

## Consequences

A GSAS user opens an `.EXP` with its data files beside it, a MAUD user an analysis saved with its data, and a TOPAS user an input file with its pattern. A project edi cannot hold whole is refused with the record
that stops it, so nothing is lost without a word.
