---
category_glyph: "\ue267"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="scattering-source" aria-hidden="true">&#57959;</span> Scattering source

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose the experiment's reference table

On **Experiment → Extra**, expand **Scattering source** and choose the neutron scattering-length reference. Structure overrides take precedence for the types you explicitly entered.

<!-- gui-options:guide-experiment-scattering:scatteringSource.neutron_scattering_length: -->
- Rauch &amp; Waschkowski (2003)
- Sears (1992)
<!-- /gui-options -->

A few atoms absorb neutrons strongly near a resonance, so their scattering length has an imaginary part and depends on the wavelength: Cd, Er, Eu, Gd, Lu, Pu, Rh, Sm and Yb. **Neutron resonances** says what the calculation uses for them:

- **Calculated**, the default, gives the length at the wavelength of each reflection, from the functions of [Von Dreele (2024)](https://doi.org/10.1107/S1600576724005375). They were fitted for 0.4 to 2.8 Å and are also used outside this range. With such an atom in the structure, a constant wavelength cannot be fitted.
- **None** gives the constant real length of the chosen table, as FullProf does. Use it to compare with FullProf.

Other atoms are not affected. When you open a project saved before this choice existed and it has such an atom, Messages names the atom; fit again to update the results.

<!-- gui-guide:choose-the-experiment-s-reference-table -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Choose the neutron scattering-length reference used by the experiment.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-scattering.webp?v=503ef8e3c9e8" data-gui-dark="cc6babb283f2" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Scattering source"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Scattering source"><title>Scattering source</title><defs><clipPath id="gui-clip-guide-experiment-scattering-overview-scattering-source-choose-the-experiment-s-reference-table-0-group-scattering_source"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-scattering.webp?v=503ef8e3c9e8" data-gui-dark="cc6babb283f2" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-scattering-overview-scattering-source-choose-the-experiment-s-reference-table-0-group-scattering_source)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-scattering-overview-scattering-source-choose-the-experiment-s-reference-table-0-group-scattering_source-1" data-gui-area="sidebar" data-gui-parts="[[832,245,648,119]]" d="M833.000 250.000 Q833.000 246.000 837.000 246.000 L1475.000 246.000 Q1479.000 246.000 1479.000 250.000 L1479.000 359.000 Q1479.000 363.000 1475.000 363.000 L837.000 363.000 Q833.000 363.000 833.000 359.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
