# 0139. Projects from GSAS, MAUD, TOPAS and Jana2020

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** 🟡 GSAS `.EXP` in `core/src/gsas_exp_project.cpp`; MAUD, TOPAS and Jana2020 to follow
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

## What EasyDiffraction does not have

GSAS's background functions 2 (cosine series), 4, 5 and 6 (power series in Q), its incident spectrum functions, its
absorption and extinction corrections, multi-axis texture and its equivalence constraints.

## Consequences

A GSAS user opens an `.EXP` with its data files beside it. A project edi cannot hold whole is refused with the record
that stops it, so nothing is lost without a word.
