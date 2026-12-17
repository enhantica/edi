---
category_glyph: "\ue203"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="excluded-region" aria-hidden="true">&#57859;</span> Excluded regions

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> <a class="ed-tag ed-tag--workflow" data-ed-tag="purpose" data-ed-token="refinement" href="../../user-guide/glossary/#fitting" title="Fitting measured data"><span class="ed-reference-icon" aria-hidden="true"></span>fitting</a></p>

Shown: with measured data.
<!-- /group-tags -->

An excluded region removes a measurement interval from the fit, which is a different choice from modelling it with a [background](background.md).

## Exclude an interval

Use **Excluded regions** on the Experiment page to declare intervals that should not be fitted. The group appears once the experiment has measured data. Check the boundaries against the pattern. An excluded region remains a deliberate omission from the analysis; it does not repair the model of that interval.

**Estimate**, beside **Append new region**, adds the regions edi finds in the measured powder pattern: the low-angle direct-beam region of constant-wavelength data, and the noisy ends of time-of-flight data. Only regions not already excluded are added, next to the regions already there, as one edit, which **Undo** reverses. When nothing new is found, a note under the buttons says why and the regions stay as they are. Estimate is off for single-crystal data and for an experiment without measured data, and its tooltip says so.

The same detection runs in two other places, with different rules:

| Action | Something found | Nothing found |
| --- | --- | --- |
| **Estimate** | Adds the new regions, keeps the existing ones | Keeps the existing regions; a note says why |
| Loading popup, **Automatic excluded regions** checked | Replaces the regions with those found | Removes the earlier regions |
| Python `excluded_regions.auto_detect()` | Replaces the regions with those found | Keeps the existing regions; returns an empty tuple |

Save the project to keep its background settings and excluded regions.

<!-- gui-guide:exclude-an-interval -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Set the boundaries of regions omitted from fitting.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-exclusions.webp?v=2cfe762809df" data-gui-dark="de238dd38c7d" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Excluded intervals"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Excluded intervals"><title>Excluded intervals</title><defs><clipPath id="gui-clip-guide-experiment-exclusions-overview-excluded-regions-exclude-an-interval-0-excludedRegions-list"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-exclusions.webp?v=2cfe762809df" data-gui-dark="de238dd38c7d" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-exclusions-overview-excluded-regions-exclude-an-interval-0-excludedRegions-list)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-exclusions-overview-excluded-regions-exclude-an-interval-0-excludedRegions-list-1" data-gui-area="sidebar" data-gui-parts="[[846,252,620,117]]" d="M847.000 257.000 Q847.000 253.000 851.000 253.000 L1461.000 253.000 Q1465.000 253.000 1465.000 257.000 L1465.000 364.000 Q1465.000 368.000 1461.000 368.000 L851.000 368.000 Q847.000 368.000 847.000 364.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
