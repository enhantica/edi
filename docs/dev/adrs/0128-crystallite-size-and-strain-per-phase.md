# ADR-0128: Crystallite size and strain per phase

**Status:** Proposed

Amends [ADR-0096](0096-fullprof-project-import.md) and [ADR-0097](0097-gsas-ii-project-import.md).
Extends [ADR-0116](0116-shared-parameters-and-the-parametric-mode.md).

## Context

crysta ADR-0144 gives each phase of an experiment its own size and strain model: a crystallite
shape, spherical harmonics, a quadratic form, an ellipsoid or an axial form for size, and an
isotropic or Stephens model for strain. The coefficients depend on the phase's Laue class, so
they cannot be fixed `_peak` columns. Edi held only the experiment's isotropic TOF size and strain
terms, and its FullProf and GSAS-II imports folded anisotropic models away or refused them.

## Decision

1. **Model.** An experiment holds a `sample_broadening` row per linked structure, keyed by
   `structure_id` like the texture row, and the `size_coefficients` and `strain_coefficients`
   loops keyed by structure and basis label. Field names, units and tokens are crysta's
   dictionary rows, so the file items are the same in both programs.
2. **File.** The `.edi` file writes `_sample_broadening`, `_size_coefficient` and
   `_strain_coefficient` after the texture loop. A row whose models are both `none` is not
   written. The computed `_refln` size and strain columns and the shape's crystallite values
   are written by crysta and are never read back.
3. **Calculation.** The adapter passes the rows to crysta beside the linked structures. A row or
   coefficient naming a structure the experiment does not link is refused, as for texture.
4. **Imports.** FullProf's size models 15 to 22 and its strain models for the Laue classes, and
   GSAS-II's uniaxial and generalized size and mustrain, become the phase's models. A coefficient
   outside crysta's basis for the class is refused, naming it. This replaces ADR-0096's refusal of
   anisotropic size models and ADR-0097's fold of size and microstrain into the widths.
5. **Shared groups across phases.** The experiment-level isotropic TOF size and strain terms of a
   file saved before this change are read into each linked phase's row as one ADR-0116 shared
   group, so the fitted value is still one number. Such a group spans the phases of one
   experiment and its ties are built in every fit kind, not only in a joint fit. The old
   parameter names read as the group's name.

## Consequences

- A project without anisotropic broadening keeps its numbers. A file from before this change
  reads, fits and saves with one value per experiment for each isotropic term, now written
  per phase.
- Python reaches the rows as `experiment.sample_broadening['<phase>']` and the reflection table
  through `experiment.apparent_sizes()`.
