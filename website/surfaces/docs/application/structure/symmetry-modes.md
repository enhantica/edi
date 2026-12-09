---
category_glyph: "\uf83e"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#63550;</span> Symmetry modes

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a></p>

Shown: magnetic structure with symmetry modes.
<!-- /group-tags -->

On **Structure → Main**, expand **Symmetry modes** when the selected magnetic structure includes modes. The table groups modes by irreducible representation (irrep). Each group shows its order-parameter direction and total amplitude. Each mode shows its short name, site and amplitude. Hover over the short name to see the full ISODISTORT name.

Edit a mode's **Amplitude** in Bohr magnetons (μB) to update the moments shown in [Magnetic moments](magnetic-moments.md). The group total is the square root of the sum of its squared mode amplitudes.

A Mode-based structure also shows a table for each enabled family of distortion modes, displacive, occupancy and strain, in the same layout: each mode's label, the sites it moves where that applies, and its amplitude, which you can edit and fit. Rotational modes imported from a file are listed with their amplitudes held.

## Mode types {#mode-types}

On **Structure → Main**, the **Mode types** group at the bottom has one row per family of symmetry modes: **Magnetic** (for a magnetic structure), **Displacive**, **Occupancy** and **Strain**. Each row's **Description** is **Atom-based** or **Mode-based**.

- **Mode-based** decomposes the structure into that family's modes, against its parent space group and transform as recorded with the structure (its own space group when there is no parent record), using the structure's own sites. The family's mode amplitudes then appear in its mode table and in the **Parameters** table of Analysis, where they can be fitted. The coordinates, occupancies, cell or moments they drive are shown greyed, as derived values.
- **Atom-based** switches the family back to individual values. The values the modes gave stay in the sites, cell or moments.

Each switch is one edit that **Undo** reverses. Switching a family back to Mode-based with the structure unchanged restores the same modes and amplitudes. If a family has no modes for this structure, or the decomposition is refused, nothing changes.
