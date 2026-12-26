---
category_glyph: "\ue261"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="instrument" aria-hidden="true">&#57953;</span> Instrument

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Set the measurement conditions

Select an experiment on **Experiment → Main**, then expand **Instrument**. Enter the measurement conditions in the units shown. The available fields depend on the experiment type: constant-wavelength measurements use a wavelength; time-of-flight measurements use calibration coefficients.

**Facility** and **Instrument** record where the measurement was made. After you load a data file into an experiment, choose each from its list. Otherwise they show what the saved or loaded experiment states. Check the numerical settings against the measurement before fitting peak positions.

See [calibration and peak positions](../../physics/calibration.md) for the equations and conventions. Set peak shapes separately in [Peak profiles](peak-profile.md).

<!-- gui-guide:set-the-measurement-conditions -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect the measurement conditions and calibration parameters.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-instrument.webp?v=33e45f2b3dd1" data-gui-dark="4fa00e5dc2a2" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Instrument"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Instrument"><title>Instrument</title><defs><clipPath id="gui-clip-guide-experiment-instrument-overview-instrument-set-the-measurement-conditions-0-group-instrument"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-instrument.webp?v=33e45f2b3dd1" data-gui-dark="4fa00e5dc2a2" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-instrument-overview-instrument-set-the-measurement-conditions-0-group-instrument)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-instrument-overview-instrument-set-the-measurement-conditions-0-group-instrument-1" data-gui-area="sidebar" data-gui-parts="[[832,161,648,189]]" d="M833.000 166.000 Q833.000 162.000 837.000 162.000 L1475.000 162.000 Q1479.000 162.000 1479.000 166.000 L1479.000 345.000 Q1479.000 349.000 1475.000 349.000 L837.000 349.000 Q833.000 349.000 833.000 345.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
