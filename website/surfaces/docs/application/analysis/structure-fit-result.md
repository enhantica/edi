---
category_glyph: "\ue23d"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="fit-result-phase" aria-hidden="true">&#57917;</span> Structure fit result

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> <a class="ed-tag ed-tag--workflow" data-ed-tag="purpose" data-ed-token="refinement" href="../../user-guide/glossary/#fitting" title="Fitting measured data"><span class="ed-reference-icon" aria-hidden="true"></span>fitting</a></p>

Shown: recorded fit.
<!-- /group-tags -->

## Use this group

On **Analysis → Extra**, expand **Structure fit result**. It reports the structure's reflection agreement for each experiment. This group is read-only. See [Structure fit result](../../physics/parameters.md#fit-result-phase) in the parameter reference.

A Le Bail or Pawley structure has no R<sub>Bragg</sub>, R<sub>F</sub> or magnetic R: its intensities are taken from the pattern, so there is no calculated intensity to compare them with. The **Least-squares fit results** window shows "—" for them, with the reason in the tooltip.

<!-- gui-guide:use-this-group -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect the structure contributions recorded for each experiment.</p>
<a class="gui-image-link" href="../../assets/gui/joint/joint-structure-results.webp?v=0a6f510172b9" data-gui-dark="e656bf907562" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Structure fit result (2)"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Structure fit result (2)"><title>Structure fit result (2)</title><defs><clipPath id="gui-clip-joint-structure-results-overview-structure-fit-result-use-this-group-0-group-fit_result_phase"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/joint/joint-structure-results.webp?v=0a6f510172b9" data-gui-dark="e656bf907562" width="1480" height="800" clip-path="url(#gui-clip-joint-structure-results-overview-structure-fit-result-use-this-group-0-group-fit_result_phase)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="joint-structure-results-overview-structure-fit-result-use-this-group-0-group-fit_result_phase-1" data-gui-area="sidebar" data-gui-parts="[[765,245,715,180]]" d="M766.000 250.000 Q766.000 246.000 770.000 246.000 L1475.000 246.000 Q1479.000 246.000 1479.000 250.000 L1479.000 420.000 Q1479.000 424.000 1475.000 424.000 L770.000 424.000 Q766.000 424.000 766.000 420.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
