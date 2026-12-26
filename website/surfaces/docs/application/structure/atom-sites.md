---
category_glyph: "\ue253"
template: gui.html
---

# <span class="ed-reference-icon" data-reference-category="atom-site" aria-hidden="true">&#57939;</span> Atom sites

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Edit a site

On **Structure → Main**, expand **Atom sites**. Select a row and edit its label, atom type, fractional coordinates and occupancy. Check its Wyckoff position and any coordinates controlled by symmetry.

Use the add or duplicate controls for another site, and the remove control to delete one. Each row represents an independent crystallographic site, rather than every symmetry-generated atom shown in the picture. Under Le Bail or Pawley, set in the **Calculation** column of [Structures](structures.md), this group is hidden; its values are kept and come back with Rietveld.

Choose the displacement representation for the site, then edit its values in [Atomic displacement](atomic-displacement.md). See [coordinates and symmetry](../../physics/crystallography.md) and [occupancy and scattering](../../physics/diffraction.md#eq-nuclear-structure-factor).

<!-- gui-guide:edit-a-site -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Inspect atom types, fractional coordinates and occupancies.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-structure-atoms.webp?v=8bbaf0d694ff" data-gui-dark="3eba748a6476" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Atom sites"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Atom sites"><title>Atom sites</title><defs><clipPath id="gui-clip-guide-structure-atoms-overview-atom-sites-edit-a-site-0-atomSites-list"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-structure-atoms.webp?v=8bbaf0d694ff" data-gui-dark="3eba748a6476" width="1480" height="800" clip-path="url(#gui-clip-guide-structure-atoms-overview-atom-sites-edit-a-site-0-atomSites-list)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-structure-atoms-overview-atom-sites-edit-a-site-0-atomSites-list-1" data-gui-area="sidebar" data-gui-parts="[[846,294,620,156]]" d="M847.000 299.000 Q847.000 295.000 851.000 295.000 L1461.000 295.000 Q1465.000 295.000 1465.000 299.000 L1465.000 445.000 Q1465.000 449.000 1461.000 449.000 L851.000 449.000 Q847.000 449.000 847.000 445.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[655.203125,0,72.25,77]]" d="M656.203 5.000 Q656.203 1.000 660.203 1.000 L722.453 1.000 Q726.453 1.000 726.453 5.000 L726.453 72.000 Q726.453 76.000 722.453 76.000 L660.203 76.000 Q656.203 76.000 656.203 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
