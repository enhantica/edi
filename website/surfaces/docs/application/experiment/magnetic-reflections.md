---
category_glyph: "\ue22e"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57902;</span> Magnetic reflections

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>

Shown: magnetic structure on a powder pattern.
<!-- /group-tags -->

## Use this group

On **Experiment → Extra**, expand **Magnetic reflections**. It is shown while a structure with magnetic moments is linked to a powder pattern, with one row per such structure. Each row sets the smallest d down to which that structure's magnetic reflections are calculated; none are calculated below it.

- **Auto** derives the d from the magnetic form factors and shows it read-only.
- **Manual** takes a typed d, starting from the derived one, or from the smallest measured d when none is derived.
- **Full** calculates every reflection and shows the smallest d of the measured range, read-only.

**Reflections** counts the magnetic reflections each structure keeps in its reflection list.
