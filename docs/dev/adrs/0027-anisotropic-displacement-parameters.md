# ADR-0027 — Anisotropic displacement parameters

- **Status:** Proposed
- **Date:** 2026-10-06
- **Implementation:** 🟡 Partially implemented — the model, files, Python views, the app's Atomic displacement group
  and the ellipsoids are built; the Y2O3 beta page and its CLI project agree with FullProf
- **Priority:** High
- **Forward constraint (binding on new features):** a site's displacement stays in the type its file or its user
  declared, and every conversion between types is crysta's. edi computes no conversion, no
  site-symmetry tie and no equivalent value of its own.

## Context

diffraction-lib offers five displacement types (`Biso`, `Uiso`, `Bani`, `Uani`, `beta`) and an `atom_site_aniso`
category with one row per anisotropic site. Until now edi stored every site's displacement as B: it converted a
declared `Uiso` at load, so a saved file lost the type, and it refused the anisotropic types. crysta now holds all
five types and the tensor: it converts between them, ties the components a site's symmetry
fixes, and calculates and fits with them. edi has to carry the same model in its core, files, Python library and
app.

## Decision

1. **Model and files.** `AtomSite.adp_type` holds the declared type, `Biso` when a file declares none, and
   `adp_iso` holds the value in that type. An anisotropic site has a row of the structure's `atom_site_aniso`
   collection, keyed by the site id, with `adp_11` … `adp_23` in its type. Rows exist exactly for the anisotropic
   sites: a load refuses a row for any other site and gives an anisotropic site without one the tensor of its
   isotropic value, as a type change does (point 2), a component that is exactly 0 carrying no uncertainty. A CIF
   site takes the type
   `_atom_site_adp_type` declares, its numbers converted to it; a site that declares none is `Biso`, a U value
   converted, unless a tensor row states its type. A declared type outside the five, an anisotropic type without a
   tensor row, an isotropic one with a row, a row naming no site, a tensor loop without its id column and a second
   tensor loop refuse. A site's rename renames
   its row, in a project or not, and a held row is never renamed on its own; removing a site removes it;
   duplicating one copies it.
2. **One conversion, crysta's.** Changing a site's type (`AtomSite.adp_type` from Python, the app's type cell)
   converts its values through crysta at the structure's symmetry-completed cell, their uncertainty and fit start
   with them where the change only rescales them. A site not yet held by a structure is being declared, so it takes
   the type with its values as given. Whenever the sites change, the rows follow
   their types (`sync_atom_site_aniso`): a missing row is the tensor of the site's isotropic value, and an
   anisotropic site's `adp_iso` is its tensor's equivalent value, both computed by crysta; a different equivalent
   replaces the scalar without the old value's uncertainty and fit start. The Analysis table lists a site's tensor
   components with the site, after its own fields.
3. **Ties.** Which tensor components a site's symmetry leaves free is crysta's `adp_ties`, reported through
   `structure_ties` like the cell and coordinate ties, so the app shows a tied component disabled and a fit refines
   only the free ones.
4. **App.** The Atomic displacement group edits the model: the type, the isotropic value of an isotropic site,
   and the tensor components of an anisotropic one. Bani and Uani show their read-only equivalents, B eq and U eq.
   The Iso/eq cell is empty for beta. Switch to Biso to read the converted isotropic B. The structure view
   draws each anisotropic site's ellipsoid from its tensor, turned Cartesian with the cell's orthogonalisation
   matrix, U = M U\* Mᵀ.
   The isotropic, equivalent and tensor cells are `ParameterCell`s with up to five significant digits for
   ordinary decimal values; a cell too narrow shows fewer digits, never a smaller font (ADR-0017 §21). The
   equivalent value of an anisotropic site carries the computed mark, never the user-constraint one (ADR-0116 §8). Scientific notation follows the shared parameter display rules in [ADR-0051](0051-names-and-numbers-from-the-dictionary.md).

## Consequences

- A declared `Uiso` round-trips as `Uiso`, as every other type does.
- The app's draft previews are gone: what the group shows is what is calculated and saved.
- An edit of a tensor component reaches the equivalent value at the next calculation, or when the sites change.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Convert in edi, with its own copy of the metric arithmetic | Rejected: two copies of one conversion drift, and crysta makes U\* the only hub. |
| Keep storing B and convert at save | Rejected: the owner's rule is to stay in the type read until the user changes it. |
| Six tensor columns on `AtomSite` | Rejected: diffraction-lib and CIF keep the tensor in its own loop, keyed by site. |

Independent Save observations bind each distinct profile-schema field once. When the profile
inventory includes CWL fields, the additional CWL declarations are a set union, not a second
binding pass. Duplicate-owner/path and parameter-identity checks remain required for every
observed slot, with the existing anisotropic repeated-Save cases retaining their references.
