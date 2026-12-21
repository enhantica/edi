---
category_glyph: "\ue26d"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57965;</span> k-vector search

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Mark peaks and find k

On **Experiment → Tools**, expand **k-vector search**. Press **Mark peaks**, then click the peaks on the pattern chart that the crystal structure leaves unexplained; the table lists each mark with its position and, after a search, its role. Press **Find k** to rank the propagation vectors that index the marked peaks, with the commensurate special points first; choosing one opens the [magnetic symmetry analysis](../structure/magnetic-analysis.md) for it, where the magnetic space groups it allows are added as magnetic structures.

The marks belong to the experiment's k search and stay until **Clear**; a change of the data or of the linked structures retires a search, so mark the peaks again.
