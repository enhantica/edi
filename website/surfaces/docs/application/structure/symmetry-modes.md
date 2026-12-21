---
category_glyph: "\uf83e"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#63550;</span> Symmetry modes

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a></p>

Shown: magnetic structure with symmetry modes.
<!-- /group-tags -->

On **Structure → Main**, expand **Symmetry modes** when the selected magnetic structure includes modes. The table groups modes by irreducible representation (irrep). Each group shows its order-parameter direction and total amplitude. Each mode shows its short name, site and amplitude. Hover over the short name to see the full ISODISTORT name.

Edit a mode's **Amplitude** in Bohr magnetons (μB) to update the moments shown in [Magnetic moments](magnetic-moments.md). The group total is the square root of the sum of its squared mode amplitudes.

To switch the magnetic family between Atom-based and Mode-based, use the **Modes** cell of the [Structures](structures.md) table; the displacive, occupancy and strain families are described in [Mode types](mode-types.md).
