---
category_glyph: "\uf043"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#61507;</span> Surface roughness

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Use this group

On **Experiment → Extra**, expand **Surface roughness**. A powder pressed flat has a rough surface, and in a Bragg-Brentano diffractometer part of the intensity is lost there at low angles. Without a correction, a fit makes up for it with displacement parameters that are too small, or even negative.

- **None** makes no correction.
- **Suortti** corrects with two parameters, a and b. There is no loss at b = 0 or a = 1.
- **Pitschke** corrects with two parameters, a and b. There is no loss at a = 0.

Choosing a model states that the sample is flat and was measured in symmetric reflection; do not use it for a capillary or for transmission data. Time-of-flight, single-crystal and total-scattering data cannot have the correction, nor can an experiment with a cylinder [absorption](absorption.md): the group then gives the reason instead of the choice.

Both models start at a = 0 and b = 0, which changes nothing. Fit the scale, cell, background, widths and structure first, then free a and b and fit again. The models were made for X-rays; for neutrons, a and b only describe how the intensity falls at low angles.

Roughness and displacement parameters change the intensities in a similar way. Fit them together only when the pattern reaches low angles, and check their correlation and uncertainties.
