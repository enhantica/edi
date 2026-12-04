---
category_glyph: "\uf610"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#62992;</span> Experiments

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Select or create an experiment

On **Experiment → Main**, expand **Experiments** and select a row. **Load experiment** reads one or more experiments from CIF or `.edi` files, each with its type, settings and any measured data. **Create experiment** adds a starting experiment linked to the project's structures.

Use [experiment types and labels](../../user-guide/glossary.md#experiment-types-and-labels) to distinguish sample form, probe and beam mode. Choose the measurement type before importing measured data. Until data are loaded, the experiment uses a simulation range. A project can contain measured experiments and simulations; fitting uses the measured data.

<!-- gui-guide:select-or-create-an-experiment -->
<div class="gui-viewer" markdown="1">


=== "<span class='gui-fa' aria-hidden='true'>&#61587;</span>Load experiment"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Import the experiment file, including measured intensities and instrument settings.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-create.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Load experiment"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Load experiment"><title>Load experiment</title><defs><clipPath id="gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-load"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-create.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-load)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-load-1" data-gui-area="sidebar" data-gui-parts="[[1035.3333333333333,400,208.33333333333326,39]]" d="M1036.333 405.000 Q1036.333 401.000 1040.333 401.000 L1238.667 401.000 Q1242.667 401.000 1242.667 405.000 L1242.667 434.000 Q1242.667 438.000 1238.667 438.000 L1040.333 438.000 Q1036.333 438.000 1036.333 434.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

=== "<span class='gui-fa' aria-hidden='true'>&#61525;</span>Create experiment"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Add an experiment and choose its measurement type.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-create.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Create experiment"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Create experiment"><title>Create experiment</title><defs><clipPath id="gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-create"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-create.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-create)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-create-overview-experiments-select-or-create-an-experiment-0-experiments-create-1" data-gui-area="sidebar" data-gui-parts="[[813,400,208.33333333333337,39]]" d="M814.000 405.000 Q814.000 401.000 818.000 401.000 L1016.333 401.000 Q1020.333 401.000 1020.333 405.000 L1020.333 434.000 Q1020.333 438.000 1016.333 438.000 L818.000 438.000 Q814.000 438.000 814.000 434.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->

## Load a powder pattern

Create or select an experiment first. Open **Load ▾** and choose **From file…** under **Measured data**. Text files may contain `x y` or `x y sigma` columns separated by spaces, tabs or commas.

| Measurement | x axis |
| --- | --- |
| Constant wavelength | 2θ in degrees |
| Time of flight | Time in microseconds |

Once the file is read, one popup asks only what the file cannot say and offers the automatic starting steps. A
constant-wavelength experiment that still has the starting wavelength is asked for it, and a time-of-flight experiment
for its d-to-TOF conversion (DIFC); an experiment that already has the value is not asked. Three check boxes follow,
each checked: **Automatic excluded regions** lists the low-angle direct-beam region found in a constant-wavelength
powder pattern as an editable suggestion, **Automatic background** sets the background to automatic estimation and
estimates it from the data outside the excluded regions, and **Automatic scale** brings the calculated pattern to the
data's level. A checked step computes its result for the new data in place of what the experiment had for earlier data;
unchecking it keeps the existing values. **OK** loads the data and applies the checked steps as one
step, so **Undo** restores the experiment as it was; **Cancel** loads nothing. The popup can be skipped for loads that
ask no value with **Preferences → Projects → Loading measured data: Apply the defaults**.

Check the import message for skipped or adjusted rows and for what the automatic steps did. After loading, the measured
points define the range and the experiment type is fixed. Instrument, profile, background and exclusions are retained
unless a checked step replaced them. Use the same **Load ▾ → Measured data → From file…** route to replace the data;
**Undo** restores the preceding state.

<!-- gui-guide:load-a-powder-pattern -->
<div class="gui-viewer" markdown="1">


=== "Experiments"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Select the measurement to inspect.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-data.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Experiments"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Experiments"><title>Experiments</title><defs><clipPath id="gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-list"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-data.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-list)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-list-1" data-gui-area="sidebar" data-gui-parts="[[813,168,653,78]]" d="M814.000 173.000 Q814.000 169.000 818.000 169.000 L1461.000 169.000 Q1465.000 169.000 1465.000 173.000 L1465.000 241.000 Q1465.000 245.000 1461.000 245.000 L818.000 245.000 Q814.000 245.000 814.000 241.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

=== "spodi.xye"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Select an experiment or load measured data.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-data.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: spodi.xye"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="spodi.xye"><title>spodi.xye</title><defs><clipPath id="gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-file-0"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-data.webp?v=966b69b73190" data-gui-dark="63d6dd7df0a7" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-file-0)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-data-overview-experiments-load-a-powder-pattern-0-experiments-file-0-1" data-gui-area="sidebar" data-gui-parts="[[984,207,56.078125,39]]" d="M985.000 212.000 Q985.000 208.000 989.000 208.000 L1035.078 208.000 Q1039.078 208.000 1039.078 212.000 L1039.078 241.000 Q1039.078 245.000 1035.078 245.000 L989.000 245.000 Q985.000 245.000 985.000 241.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->
