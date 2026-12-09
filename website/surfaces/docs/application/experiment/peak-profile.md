---
category_glyph: "\ue262"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="peak-profile" aria-hidden="true">&#57954;</span> Peak profile · Instrument

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose a profile

On **Experiment → Main**, expand **Peak profile · Instrument**. Choose a profile appropriate to the experiment, then inspect or edit the displayed width, mixing and asymmetry parameters. The selector follows the experiment type.

The choices shown for this experiment link to their equations:

<!-- gui-options:guide-experiment-profile:peak_profile.function:peak_profile -->
- [Gaussian](../../physics/profiles/cw/#eq-cwl-pseudovoigt)
- [Lorentzian](../../physics/profiles/cw/#eq-cwl-pseudovoigt)
- [Pseudo-Voigt](../../physics/profiles/cw/#eq-caglioti)
- [Pseudo-Voigt + Bérar-Baldinozzi asymmetry](../../physics/profiles/cw/#eq-berar-baldinozzi)
- [Thompson-Cox-Hastings pseudo-Voigt (TCH)](../../physics/profiles/cw/#eq-tch)
- [Thompson-Cox-Hastings pseudo-Voigt (TCH) + Finger-Cox-Jephcoat asymmetry (FCJ)](../../physics/profiles/cw/#eq-fcj)
<!-- /gui-options -->

Compare peak widths and shapes across the pattern before choosing parameters to fit. See [peak profiles](../../physics/profiles/index.md) for the full models.

<!-- gui-guide:choose-a-profile -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Choose the peak shape and edit its profile parameters.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-profile.webp?v=8f160c12231a" data-gui-dark="65ab7b81da75" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Peak profile"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Peak profile"><title>Peak profile</title><defs><clipPath id="gui-clip-guide-experiment-profile-overview-peak-profile-choose-a-profile-0-group-peak"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-profile.webp?v=8f160c12231a" data-gui-dark="65ab7b81da75" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-profile-overview-peak-profile-choose-a-profile-0-group-peak)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-profile-overview-peak-profile-choose-a-profile-0-group-peak-1" data-gui-area="sidebar" data-gui-parts="[[740,329,740,189]]" d="M741.000 334.000 Q741.000 330.000 745.000 330.000 L1475.000 330.000 Q1479.000 330.000 1479.000 334.000 L1479.000 513.000 Q1479.000 517.000 1475.000 517.000 L745.000 517.000 Q741.000 517.000 741.000 513.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->

## Set the calculation window

On **Experiment → Main**, expand **Peak profile** and find **Peak cutoff** beside **Profile**. Set how far each peak is calculated, in multiples of its full width at half maximum. Check the pattern after changing the window, especially for broad tails.

This controls the calculation window; fit profile parameters on [Analysis](../analysis/index.md#choose-free-parameters).

<!-- gui-guide:set-the-calculation-window -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Set the peak calculation window in multiples of the full width at half maximum.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-cutoff.webp?v=3970f57321fb" data-gui-dark="1f815ebc2ea0" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Peak cutoff"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Peak cutoff"><title>Peak cutoff</title><defs><clipPath id="gui-clip-guide-experiment-cutoff-overview-peak-profile-set-the-calculation-window-0-peak_profile-cutoff_widths"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-cutoff.webp?v=3970f57321fb" data-gui-dark="1f815ebc2ea0" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-cutoff-overview-peak-profile-set-the-calculation-window-0-peak_profile-cutoff_widths)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-cutoff-overview-peak-profile-set-the-calculation-window-0-peak_profile-cutoff_widths-1" data-gui-area="sidebar" data-gui-parts="[[754,168,354.25,56]]" d="M755.000 173.000 Q755.000 169.000 759.000 169.000 L1103.250 169.000 Q1107.250 169.000 1107.250 173.000 L1107.250 219.000 Q1107.250 223.000 1103.250 223.000 L759.000 223.000 Q755.000 223.000 755.000 219.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
