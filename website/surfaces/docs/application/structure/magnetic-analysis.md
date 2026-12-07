---
category_glyph: "\ue257"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57943;</span> Magnetic symmetry analysis

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Find the magnetic space groups

On **Structure → Tools**, expand **Magnetic symmetry analysis** and press **Magnetic symmetry analysis…**. The dialog lists the magnetic space groups the current Crystal structure allows for a propagation vector k, as a graph of groups by level or as a table, with each magnetic site's allowed moment components. Choose k from the special points of the space group or type one, tick the magnetic sites, select the groups you want and press **Add**: each becomes a [Magnetic structure](magnetic-space-group.md) of the project, with its [propagation vector](propagation-vectors.md) and [magnetic moments](magnetic-moments.md) ready to refine.

A Magnetic structure is analysed from the Crystal structure it came from: select that structure first.
