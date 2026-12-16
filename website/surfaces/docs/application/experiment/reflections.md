---
category_glyph: "\ue22e"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="refln" aria-hidden="true">&#57902;</span> Reflections

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Use this group

For a powder experiment, open **Experiment → Info** and expand **Reflections**; for a single-crystal experiment, it is on **Experiment → Extra**, with its include and exclude controls. It lists the Bragg reflections of each linked structure. This group is read-only. See [Reflections](../../physics/parameters.md#refln) in the parameter reference.

For a Le Bail or Pawley structure the rows show **F² extracted**, the squared structure factor taken from the measured pattern, in place of the calculated F, F² and |F_M⊥|². A Pawley structure also shows its **s.u.** for fitted intensities. A Pawley structure imported from FullProf with fixed relative intensities shows the held F² converted from the intensity file (divided by multiplicity and the Lorentz factor at the starting cell), with no s.u. The values are in the units of F² calc, so they compare directly with a Rietveld F².

<!-- gui-guide:use-this-group -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Read the Bragg reflections.</p>
<a class="gui-image-link" href="../../assets/gui/sc/group-refln.webp?v=42001e3f1332" data-gui-dark="756a2377fce0" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Reflections (220)"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Reflections (220)"><title>Reflections (220)</title><defs><clipPath id="gui-clip-group-refln-overview-reflections-use-this-group-0-group-refln"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/sc/group-refln.webp?v=42001e3f1332" data-gui-dark="756a2377fce0" width="1480" height="800" clip-path="url(#gui-clip-group-refln-overview-reflections-use-this-group-0-group-refln)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="group-refln-overview-reflections-use-this-group-0-group-refln-1" data-gui-area="sidebar" data-gui-parts="[[832,245,648,489.5]]" d="M833.000 250.000 Q833.000 246.000 837.000 246.000 L1475.000 246.000 Q1479.000 246.000 1479.000 250.000 L1479.000 729.500 Q1479.000 733.500 1475.000 733.500 L837.000 733.500 Q833.000 733.500 833.000 729.500 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
