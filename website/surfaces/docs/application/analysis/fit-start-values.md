---
category_glyph: "\ue275"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="fit-parameter" aria-hidden="true">&#57973;</span> Fit start values

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> <a class="ed-tag ed-tag--workflow" data-ed-tag="purpose" data-ed-token="refinement" href="../../user-guide/glossary/#fitting" title="Fitting measured data"><span class="ed-reference-icon" aria-hidden="true"></span>fitting</a></p>

Shown: after a fit.
<!-- /group-tags -->

## Inspect the last starting values

On **Analysis → Info**, expand **Fit start values**. The read-only table records the free parameters' values and uncertainties before the last fit. Use **Undo** to restore that preceding state when needed.

See [uncertainties and correlations](../../physics/minimization.md#eq-covariance) when assessing a result.

<!-- gui-guide:inspect-the-last-starting-values -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect the free parameters before the last fit; use Undo to restore that state.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-analysis-start-values.webp?v=a4ccda21f11c" data-gui-dark="cdf62439926e" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Fit start values"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Fit start values"><title>Fit start values</title><defs><clipPath id="gui-clip-guide-analysis-start-values-overview-fit-start-values-inspect-the-last-starting-values-0-fitStart-list"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-analysis-start-values.webp?v=a4ccda21f11c" data-gui-dark="cdf62439926e" width="1480" height="800" clip-path="url(#gui-clip-guide-analysis-start-values-overview-fit-start-values-inspect-the-last-starting-values-0-fitStart-list)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-analysis-start-values-overview-fit-start-values-inspect-the-last-starting-values-0-fitStart-list-1" data-gui-area="sidebar" data-gui-parts="[[846,168,620,448.5]]" d="M847.000 173.000 Q847.000 169.000 851.000 169.000 L1461.000 169.000 Q1465.000 169.000 1465.000 173.000 L1465.000 611.500 Q1465.000 615.500 1461.000 615.500 L851.000 615.500 Q847.000 615.500 847.000 611.500 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
