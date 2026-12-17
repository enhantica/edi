---
category_glyph: "\uf83e"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#63550;</span> Mode types

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>

Shown: any structure; a family's mode table when that family is mode-based.
<!-- /group-tags -->

A structure can describe its atom sites, cell and moments directly, or through the amplitudes of symmetry modes of a parent structure. The **Modes** cell of the [Structures](structures.md) table chooses this per family of modes, for any structure, crystal or magnetic.

## Switch a family

Click a structure's **Modes** cell to open its menu, with one entry per family: **Displacive**, **Occupancy** and **Strain**, and **Magnetic** for a magnetic structure. A checked family is Mode-based, an unchecked one Atom-based.

- **Mode-based** decomposes the structure into that family's modes, against the parent space group and transform recorded with the structure (its own space group when there is no parent record), using the structure's own sites. The family's mode amplitudes then appear in its mode group and in the **Parameters** table of Analysis, where they can be fitted. The coordinates, occupancies, cell or moments they drive are shown greyed, as derived values.
- **Atom-based** switches the family back to individual values. The values the modes gave stay in the sites, cell or moments.

Each switch is one edit that **Undo** reverses. Switching a family back to Mode-based with the structure unchanged restores the same modes and amplitudes. If a family has no modes for this structure, or the decomposition is refused, nothing changes.

The cell shows a chip for each Mode-based family, or **none** when the structure is atom-based.

## Mode groups

Each Mode-based family adds its own group on **Main**, after the other structure groups, in this order: magnetic, displacive, occupancy, strain and rotational.

- **Displacive modes**, **Occupancy modes** and **Strain modes** list each mode's label, the sites it moves where that applies, and its amplitude, which you can edit and fit.
- **Rotational modes** appears with an active displacive family when the structure's file holds rotational modes, for example an imported ISODISTORT file. Their amplitudes follow from the displacive modes, so they are shown, not edited or fitted.
- The magnetic family's group is [Symmetry modes](symmetry-modes.md).
