# ADR-0129: Crystallite size and strain per phase

**Status:** Accepted; implemented

Amends [ADR-0096](0096-fullprof-project-import.md) and [ADR-0097](0097-gsas-ii-project-import.md).
Extends [ADR-0116](0116-shared-parameters-and-the-parametric-mode.md).

## Context

crysta gives each phase of an experiment its own size and strain model: a crystallite
shape, spherical harmonics, an ellipsoid or a uniaxial (platelet or needle) form for size, and an
isotropic or Stephens model for strain. The coefficients depend on the phase's Laue class, so
they cannot be fixed `_peak` columns. Edi held only the experiment's isotropic TOF size and strain
terms, and its FullProf and GSAS-II imports folded anisotropic models away or refused them.

## Decision

1. **Model.** An experiment holds a `microstructure` row per linked structure, keyed by
   `structure_id` like the texture row, a `microstructure_shape` row for each structure whose size
   model is a crystallite shape, and the `microstructure_size_coefficients` and
   `microstructure_strain_coefficients` loops keyed by structure and basis label. Field names, units and tokens are crysta's
   dictionary rows, so the file items are the same in both programs.
2. **File.** The `.edi` file writes `_microstructure`, `_microstructure_shape`,
   `_microstructure_size_coefficient` and `_microstructure_strain_coefficient` after the texture
   loop (names chosen 2026-12-06). Only what the chosen models use
   is written: a column no row uses is left out, a cell one row does not use is `.`, and a phase
   with neither a size nor a strain model has no row. The Miller axis of a Uniaxial size
   (`size_index_h`, `size_index_k`, `size_index_l`) is in `_microstructure`, since those models have no shape row; `_microstructure_shape`
   holds the shape, its orthorhombic cylinder axis, lengths, angles and τ. Python also reaches a phase's shape items
   from its `microstructure` row. An experiment saves as `_edi.schema_version 6`, or 7 with
   a surface roughness ([0154](0154-surface-roughness-group.md)), or 8 with a number of point 10. The computed
   `_refln` size and strain columns and the shape's crystallite values are written by crysta.
3. **Calculation.** The adapter passes the rows to crysta beside the linked structures. A row or
   coefficient naming a structure the experiment does not link is refused, as for texture.
4. **Imports.** FullProf's size models 15 to 22 and its strain models for the Laue classes, and
   GSAS-II's uniaxial and generalized size and mustrain, become the phase's models (owner, 2026-12-06): GSAS-II's
   isotropic size the Isotropic terms, its uniaxial size a Uniaxial and its general ellipsoid an Ellipsoid on GSAS-II's
   law (read along A⁻¹h as GSAS-II reads it), FullProf's platelet or needle a Uniaxial and its quadratic form an
   Ellipsoid on FullProf's law. The file records the form as
   `size_ellipsoid_form` (`reciprocal`, `inverse_direct` or `quadratic_hkl`).
   The app shows an imported form as read-only. A coefficient
   outside crysta's basis for the class is refused, naming it. This replaces ADR-0096's refusal of
   anisotropic size models and ADR-0097's fold of size and microstrain into the widths. What the
   source refines carries over as a subspace, not by name: a native coefficient is free when the
   source's free terms span it, the part of a free term the class forbids stays at zero, and a free
   term whose kept part no set of native coefficients can repeat is refused, naming it. FullProf
   terms sharing a codeword keep their link through FullProf groups. FullProf's Stephens strain is
   read on constant wavelength and time of flight, in every class whose term list FullProf states,
   and written on constant wavelength for the classes whose FullProf terms are crysta's own (2/m,
   mmm, 4/m, 4/mmm, m-3, m-3m); any other is refused at export, naming the term.
   When a FullProf profile splits a written sum into instrument and phase terms, the importer
   compares the decoded instrument values within one part per billion, with an absolute floor
   of 1e-9. This also applies to the coupled CW Bérar–Baldinozzi coefficients. Refinement codes
   and multipliers must match exactly for the instrument term to share a direction.
5. **Shared groups across phases.** The experiment-level isotropic TOF size and strain terms of a
   file saved before this change are read into each linked phase's row as one ADR-0116 shared
   group, so the fitted value is still one number. Such a group spans the phases of one
   experiment and its ties are built in every fit kind, not only in a joint fit. The old
   parameter names read as the group's name. A legacy Jorgensen–Von Dreele fit with the
   first linked phase disabled and a free experiment-level Lorentzian size or strain term
   on a participating follower is refused at load. The historical fit can stop at a different
   coefficient even with the same initial value and free set. The refusal names the term and
   the participating phase. Enable the first link before migration, or declare the width per
   phase and fit it again.
6. **App.** The Experiment page's "Peak profile" group has the profile function, an "Instrument profile" section and a
   "Microstructure" section (owner, 2026-12-06), shown for every powder experiment that links a phase: a table with one
   row per linked phase, its structure's colour as Linked structures shows it, then Size model · Form · Strain model
   (owner, 2026-12-06), Form always shown: the shape, the platelet or needle, or the read-only import law, else edi's
   not-applicable "—"; the selected row (the
   first at the start) is the phase whose fields show below, six to a row (ADR-0017 §5), its size fields then its
   strain fields from a new line. "Isotropic" is a choice of each
   model and shows that kind's Gaussian and Lorentzian terms; an anisotropic model shows its own numbers, so the two
   are never set together and no note is needed. Leaving Isotropic for None, or for a model that cannot take its terms
   over, sets them to 0 and fixed with the choice, as one Undo step that brings the values, uncertainties and Free
   boxes back (owner, 2026-12-31; refused until then, when nothing could be undone). A constraint that sets or
   reads a term the new model does not have refuses the choice and is named, whatever the term's value and Free box, a
   fixed 0 included, also where a shape or an Ellipsoid would take the size over; a platelet and a needle keep the terms
   and their constraints. An alias of a phase that is left with no model refuses it too, as the phase has no row in the
   file then. Python and a file's text have no Undo, so there the choice is still
   refused while a term is not 0 and fixed. An older file's terms with the model none load as Isotropic, and its one-microstrain
   model loads as the same Isotropic terms. A shape shows its lengths and the orientation angles its
   class has. A model switch leaves the pattern as it was (owner, 2026-12-06): a new shape or Ellipsoid takes over an
   Isotropic size as a sphere with its widths; with no size an Ellipsoid's terms start at 0 and a shape's lengths at
   1e12 nm, shown as ∞; a new Uniaxial keeps the Isotropic
   terms and starts its own term at 0; the new parameters start fixed. A new shape starts afresh, never from a shape an
   earlier switch left unwritten. A CW doublet whose second line has another wavelength refuses a carry between the
   Isotropic terms and a size model, which only one line would keep, until the size is None or its terms are 0 and
   fixed; between two size models the carry stays exact. A calculation that fails says why on the plot. There is no crystallite picture. The reflection table's size and strain columns are a view option
   on the page's Settings tab (ADR-0031 §2), Reflection columns, kept in the `Experiment` settings group. A phase without the model leaves a
   shared group of the term, and the other phases keep sharing it, one phase alone too. A phase whose model uses the term
   again joins the group with the group's value and Free state, not its own, and the phase that leads the group stays the
   leader. A constraint that sets such a term refuses the choice and is named. A saved project does the same after it is
   opened. When the last phase that uses the term leaves the model, the experiment or the project, the group ends; an
   alias that would lose its target refuses the removal. A phase given another structure leaves in the same way. The
   doublet's refusal above asks only for the terms carried over.
7. **TCH X and Y.** A constant-wavelength TCH profile's Lorentzian width X tan θ + Y / cos θ adds to each phase's
   Lorentzian strain and size terms, which have the same angle dependence. X, Y and Z stay instrument terms in Peak
   profile · Instrument, filled from an instrument file and fittable on a standard. The TCH X and Y of a
   file below schema 5 stay widths and move to the phases only when the file states separate widths (ADR-0143).
   Reading a file that states them (with no `_microstructure` loop) adds a
   non-zero or free X to every linked phase's Lorentzian strain and Y to its Lorentzian size, with the free flag,
   and leaves X and Y at 0 and fixed. The old parameter names read as the first phase's copy, and with several phases
   the copies are one shared group, as in item 5, so the pattern and the fit do not change. A kind stays on the
   instrument when a phase's model of that kind has no isotropic term. Starting in schema 5, X and
   Y reopen as instrument terms even when the file has no microstructure loop. Imports keep the source's instrument X and Y; a FullProf
   pcr's own X and Y, refined on the sample, are read as each phase's terms. The FullProf export writes a phase's
   Lorentzian strain into its X; the CrysPy export, whose X and Y belong to the experiment, writes the one value all
   phases hold.
8. **Versioned experiment vocabulary.** Schema 6 writes the profile function, cutoff in widths
   and mixing in `_peak_profile`, and the instrument's broadening, asymmetry and pulse terms in
   `_instrument_profile`. A table of instrument widths lives in `_instrument_profile_table`.
   Size and strain coefficients are keyed by structure and `basis_label`. The function
   selector uses snake_case tokens. Python exposes the same categories as `experiment.peak_profile`
   and `experiment.instrument_profile`; a factory dict uses `microstructure` for the
   linked phase's own widths.
9. **Historical project loading.** The crysta dictionary maps released project names to current
   names over their original schema ranges. Both readers apply the table before resolving alias,
   fit, shared-parameter and constraint references, and use the original experiment version for
   semantic moves such as X and Y. Foreign CIF names keep their own read aliases. A save writes
   current names; independent project and structure envelopes keep their own declarations.
10. **Plain units.** A size or strain coefficient and a reflection's strain are plain numbers with a unit a reader can
    check, with no power of ten hidden in the definition: Stephens's S_HKL in Å⁻⁴ as in Stephens' paper, a platelet or
    needle term and a harmonic one in Å⁻¹, a term of the quadratic form in Å⁻³, the strain a fraction. They used to be
    FullProf's scaled numbers. A file with such a number is of `_edi.schema_version 8`, in the experiment, in
    `analysis.edi` and as the last column of a scan's results. The numbers of an older file are converted
    as it is opened, its uncertainties, starts, results and constraints too. A value given without an s.u. becomes the
    exact decimal product with all its digits, 0.0300 as `1.200e-13`
    ([ADR-0152](0152-a-finished-fit-is-judged-on-its-values.md) point 7). The file itself changes when you save. A fit
    or a scan changes only the results files it writes, which say their own units. An older program refuses the newer
    file. In a file of version 8 a value below 10⁻⁴ is written with a power of ten, `6.52e-9(84)`.
    crysta holds the one table of the factors and units. Every surface asks `units_label` with the coefficient's basis
    label, and the FullProf and GSAS-II readers and writers change to and from the other program's units at their own
    edge, so nothing between them knows a scaled number.

## Consequences

- A project without anisotropic broadening keeps its numbers. A file from before this change
  reads, fits and saves with one value per experiment for each isotropic term, now written
  per phase.
- Python reaches the rows as `experiment.microstructure['<phase>']` and
  `experiment.microstructure_shape['<phase>']`, and the reflection table
  through `experiment.apparent_sizes()`.
