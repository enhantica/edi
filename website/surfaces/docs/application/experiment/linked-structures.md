---
category_glyph: "\ue20b"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="linked-structure" aria-hidden="true">&#57867;</span> Linked structures

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose the contributing phases

On **Experiment → Main**, expand **Linked structures**. Use **Add linked structure** to select a structure already present in the project. Inspect each link's scale and derived weight fraction.

Disable a link to keep it in the project without contributing to calculation or fitting. Remove it to unlink the structure from this experiment; the structure itself remains in the project.

For several phases, fit their scales deliberately. Weight fractions are calculated from the model and scales rather than entered independently. See [scale and phase fractions](../../physics/diffraction.md#phase-fractions).

For a structure whose **Calculation** is Le Bail or Pawley ([Structures](../structure/structures.md)), the scale cannot be fitted: its free box is disabled with the reason, because the extracted intensities take its place. The exception is a Pawley structure whose intensities in this experiment are all held, as a FullProf phase with fixed relative intensities imports: its scale can be fitted. That experiment shows every weight fraction as "—": weight fractions come from the scales, and such a scale has no meaning. A single crystal cannot link such a structure.

With several experiments and several linked structures, **Phase ratios** on **Experiment → Extra** shares this experiment's ratios between the phases with the set: the other experiments keep their own overall scale and take these ratios.

<!-- gui-guide:choose-the-contributing-phases -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect phase links, scales and derived fractions.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-experiment-links.webp?v=a785550d4224" data-gui-dark="d6ad49b71a40" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Linked structures"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Linked structures"><title>Linked structures</title><defs><clipPath id="gui-clip-guide-experiment-links-overview-linked-structures-choose-the-contributing-phases-0-linkedStructure-list"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-experiment-links.webp?v=a785550d4224" data-gui-dark="d6ad49b71a40" width="1480" height="800" clip-path="url(#gui-clip-guide-experiment-links-overview-linked-structures-choose-the-contributing-phases-0-linkedStructure-list)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-experiment-links-overview-linked-structures-choose-the-contributing-phases-0-linkedStructure-list-1" data-gui-area="sidebar" data-gui-parts="[[846,336,620,78]]" d="M847.000 341.000 Q847.000 337.000 851.000 337.000 L1461.000 337.000 Q1465.000 337.000 1465.000 341.000 L1465.000 409.000 Q1465.000 413.000 1461.000 413.000 L851.000 413.000 Q847.000 413.000 847.000 409.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
