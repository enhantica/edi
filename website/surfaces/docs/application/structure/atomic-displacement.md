---
category_glyph: "\ue254"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="atom-site-aniso" aria-hidden="true">&#57940;</span> Atomic displacement

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose and edit displacement parameters

On **Structure → Main**, expand **Atomic displacement**. Choose the representation for each atom site, then edit its isotropic value or independent tensor components. Symmetry-related components remain linked.

For an anisotropic site, the equivalent isotropic value is shown for reference. Use the representation and units shown in the table; converting between B, U and β requires the cell convention. See [atomic displacement](../../physics/displacement.md). Under Le Bail or Pawley, set in the **Calculation** column of [Structures](structures.md), this group is hidden; its values are kept and come back with Rietveld.

To inspect ellipsoids, choose the displacement display in [Appearance](appearance.md#change-the-appearance).

<!-- gui-guide:choose-and-edit-displacement-parameters -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect anisotropic atomic displacement.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-structure-displacement.webp?v=0ff5f86b2960" data-gui-dark="85dc55d9c90a" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Atomic displacement (3)"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Atomic displacement (3)"><title>Atomic displacement (3)</title><defs><clipPath id="gui-clip-guide-structure-displacement-overview-atomic-displacement-choose-and-edit-displacement-parameters-0-group-atom_site_aniso"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-structure-displacement.webp?v=0ff5f86b2960" data-gui-dark="85dc55d9c90a" width="1480" height="800" clip-path="url(#gui-clip-guide-structure-displacement-overview-atomic-displacement-choose-and-edit-displacement-parameters-0-group-atom_site_aniso)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-structure-displacement-overview-atomic-displacement-choose-and-edit-displacement-parameters-0-group-atom_site_aniso-1" data-gui-area="sidebar" data-gui-parts="[[832,287,648,219]]" d="M833.000 292.000 Q833.000 288.000 837.000 288.000 L1475.000 288.000 Q1479.000 288.000 1479.000 292.000 L1479.000 501.000 Q1479.000 505.000 1475.000 505.000 L837.000 505.000 Q833.000 505.000 833.000 501.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[655.203125,0,72.25,77]]" d="M656.203 5.000 Q656.203 1.000 660.203 1.000 L722.453 1.000 Q726.453 1.000 726.453 5.000 L726.453 72.000 Q726.453 76.000 722.453 76.000 L660.203 76.000 Q656.203 76.000 656.203 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
