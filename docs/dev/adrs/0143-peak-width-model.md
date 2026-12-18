# 0143. Peak width model: combined or separate

- **Status:** Accepted
- **Date:** 2026-12-13
- **Implementation:** ✅ Implemented
- **Priority:** High

Amends [ADR-0129](0129-instrument-resolution-and-sample-broadening.md).

## Context

ADR-0129 keeps an experiment's instrument resolution and its sample broadening apart. Many users fit one set of
widths for both, as edi did before: a quick fit of a new sample has no instrument file and no use for a
microstructure. Each experiment therefore states which of the two it uses.

## Decision

1. **The item.** `_peak_profile.width_model` is `combined` (one set of widths for the instrument and the sample) or
   `separate` (the instrument resolution plus each phase's microstructure, as in ADR-0129). The widths keep their
   `_instrument_profile.*` names in both, Z included.
2. **Reading.** A file without the item is separate when it has a `_microstructure` item or loop, or an
   `_instrument_file.name`, and combined otherwise. An older file (below schema 5) without a microstructure is
   combined, so its TCH X and Y stay widths; they move to the phases only when the file states separate. A phase
   with a microstructure row always makes the experiment separate, and a file stating combined beside such a row is
   refused. edi and crysta read by one rule, crysta's `microstructure::width_model`.
3. **Writing.** crysta writes the item only when it differs from what the rest of the file implies, so every file
   saved before reads and saves unchanged.
4. **Changes.** A new experiment starts combined. Loading an instrument file makes it separate. Separate to combined
   adds each phase's isotropic size and strain to the widths with crysta's own laws, which gives the same widths at
   every reflection:
   - CW: U gains size + strain (Gaussian), W the Gaussian size, X the Lorentzian strain, Y the Lorentzian size.
   - TOF: σ₂ gains the Gaussian size, σ₁ the Gaussian strain, γ₂ the Lorentzian size, γ₁ the Lorentzian strain.

   A width a refined term was added to is refined. The microstructure rows are then removed. The change is refused,
   with the reason, and nothing changes, for an anisotropic model, phases whose size or strain differ, a resolution
   table, the 2θ width law, a pseudo-Voigt with its own mixing, a profile without the widths a term needs (the
   Lorentzian terms on a Gaussian or Lorentzian profile, or on TOF Jorgensen), a term a constraint or a Shared
   group uses, and a width that gains a term while an alias names it: the constraint or the group would set that
   width again and lose the term. Combined to separate changes nothing but the item.
5. **Surfaces.** The app shows Peak widths, one field wide, after Function in the Peak profile group's first row; combined
   hides the Instrument title and Microstructure. Python has `experiment.peak_profile.width_model`; the command line
   keeps the item through every load and save, and `edi instrument load` makes the widths separate.

## Consequences

Old projects open as they were fitted. The bundled examples are combined, except the few whose sample broadening is the point: an anisotropic strain or a size measured apart from the instrument. A combined experiment can still take an instrument file, which makes it
separate; going back to combined keeps the file's name and its values.

## Alternatives considered

- Writing the item in every file: every saved project would change on its next save.
- Converting an anisotropic model approximately: the widths would no longer be the ones fitted.
