---
category_glyph: "\ue262"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="peak-profile" aria-hidden="true">&#57954;</span> Peak profile · Instrument

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose a profile

On **Experiment → Main**, expand **Peak profile**. Choose a profile in **Function**, then inspect or edit the displayed width, mixing and asymmetry parameters. The selector follows the experiment type. It stays usable when an instrument file is loaded: a message then names the values of the file that the new function does not use, and Undo brings them back.

The choices shown for this experiment link to their equations:

<!-- gui-options:guide-experiment-profile:peak_profile.function:peak_profile -->
- [Gaussian](../../physics/profiles/cw/#eq-cwl-pseudovoigt)
- [Lorentzian](../../physics/profiles/cw/#eq-cwl-pseudovoigt)
- [Pseudo-Voigt](../../physics/profiles/cw/#eq-caglioti)
- [Pseudo-Voigt + Bérar-Baldinozzi asymmetry](../../physics/profiles/cw/#eq-berar-baldinozzi)
- [Pseudo-Voigt + Finger-Cox-Jephcoat asymmetry (FCJ)](../../physics/profiles/cw/#eq-fcj)
- [Thompson-Cox-Hastings pseudo-Voigt (TCH)](../../physics/profiles/cw/#eq-tch)
- [Thompson-Cox-Hastings pseudo-Voigt (TCH) + Finger-Cox-Jephcoat asymmetry (FCJ)](../../physics/profiles/cw/#eq-fcj)
<!-- /gui-options -->

Compare peak widths and shapes across the pattern before choosing parameters to fit. See [peak profiles](../../physics/profiles/index.md) for the full models.

<!-- gui-guide:choose-a-profile -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Choose the peak shape and edit the instrument and microstructure parameters.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-profile.webp?v=b291acc2c972" data-gui-dark="d1fc15f2a66f" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Peak profile"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Peak profile"><title>Peak profile</title><defs><clipPath id="gui-clip-guide-experiment-profile-overview-peak-profile-choose-a-profile-0-group-peak_profile"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-profile.webp?v=b291acc2c972" data-gui-dark="d1fc15f2a66f" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-profile-overview-peak-profile-choose-a-profile-0-group-peak_profile)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-profile-overview-peak-profile-choose-a-profile-0-group-peak_profile-1" data-gui-area="sidebar" data-gui-parts="[[832,329,648,189]]" d="M833.000 334.000 Q833.000 330.000 837.000 330.000 L1475.000 330.000 Q1479.000 330.000 1479.000 334.000 L1479.000 513.000 Q1479.000 517.000 1475.000 517.000 L837.000 517.000 Q833.000 517.000 833.000 513.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->

## Set the calculation window

On **Experiment → Main**, expand **Peak profile** and find **Cutoff widths** beside **Function**. Set how far each peak is calculated, in multiples of its full width at half maximum. Check the pattern after changing the window, especially for broad tails.

This controls the calculation window; fit profile parameters on [Analysis](../analysis/index.md#choose-free-parameters).

<!-- gui-guide:set-the-calculation-window -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Set the peak calculation window in multiples of the full width at half maximum.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-cutoff.webp?v=10aca78711f0" data-gui-dark="e7fa29f45ef8" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Cutoff widths"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Cutoff widths"><title>Cutoff widths</title><defs><clipPath id="gui-clip-guide-experiment-cutoff-overview-peak-profile-set-the-calculation-window-0-peak_profile-cutoff_widths"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-cutoff.webp?v=10aca78711f0" data-gui-dark="e7fa29f45ef8" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-cutoff-overview-peak-profile-set-the-calculation-window-0-peak_profile-cutoff_widths)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-cutoff-overview-peak-profile-set-the-calculation-window-0-peak_profile-cutoff_widths-1" data-gui-area="sidebar" data-gui-parts="[[846,168,308.25,56]]" d="M847.000 173.000 Q847.000 169.000 851.000 169.000 L1149.250 169.000 Q1153.250 169.000 1153.250 173.000 L1153.250 219.000 Q1153.250 223.000 1149.250 223.000 L851.000 223.000 Q847.000 223.000 847.000 219.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
