---
category_glyph: "\ue20f"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57871;</span> Pattern updates during a scan

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> <a class="ed-tag ed-tag--workflow" data-ed-tag="purpose" data-ed-token="refinement" href="../../user-guide/glossary/#fitting" title="Fitting measured data"><span class="ed-reference-icon" aria-hidden="true"></span>fitting</a> <a class="ed-tag ed-tag--workflow ed-tag--outlined" data-ed-tag="fittingMode" data-ed-token="sequential" href="../../user-guide/glossary/#sequential-fit" title="Fit a scan using the preceding result"><span class="ed-reference-icon" aria-hidden="true"></span>sequential</a> <a class="ed-tag ed-tag--workflow ed-tag--outlined" data-ed-tag="fittingMode" data-ed-token="independent" href="../../user-guide/glossary/#independent-fit" title="Fit a scan from common starting values"><span class="ed-reference-icon" aria-hidden="true"></span>independent</a></p>

Shown: with measured data.
<!-- /group-tags -->

## Choose updates during a scan

On **Analysis → Settings**, expand **Pattern updates during a scan**. Use **Adaptive** for responsive updates, or choose a fixed update policy: about once a second, every pattern with fitting waiting for the display, every pattern with the display catching up, or only at the end.

Waiting for every redraw can slow a scan. This is a display preference and does not change the fitting mode. See lesson [6.5. Sequential fits](../tutorials/lessons/6.5.md).

<!-- gui-guide:choose-updates-during-a-scan -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Choose how often the display updates while a scan is fitted.</p>
<a class="gui-image-link" href="../../assets/gui/scan/guide-analysis-pattern-updates.webp?v=8dbdea73ab3c" data-gui-dark="99eb0de33789" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Pattern updates during a scan"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Pattern updates during a scan"><title>Pattern updates during a scan</title><defs><clipPath id="gui-clip-guide-analysis-pattern-updates-overview-pattern-updates-choose-updates-during-a-scan-0-analysis-patternUpdates"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/scan/guide-analysis-pattern-updates.webp?v=8dbdea73ab3c" data-gui-dark="99eb0de33789" width="1480" height="800" clip-path="url(#gui-clip-guide-analysis-pattern-updates-overview-pattern-updates-choose-updates-during-a-scan-0-analysis-patternUpdates)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-analysis-pattern-updates-overview-pattern-updates-choose-updates-during-a-scan-0-analysis-patternUpdates-1" data-gui-area="sidebar" data-gui-parts="[[846,210,420,35]]" d="M847.000 215.000 Q847.000 211.000 851.000 211.000 L1261.000 211.000 Q1265.000 211.000 1265.000 215.000 L1265.000 240.000 Q1265.000 244.000 1261.000 244.000 L851.000 244.000 Q847.000 244.000 847.000 240.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
