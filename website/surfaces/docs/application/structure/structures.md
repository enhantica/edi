---
category_glyph: "\ue20b"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57867;</span> Structures

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Load, create or duplicate

On **Structure → Main**, expand **Structures** and select a row to make it current.

- **Create structure** adds a starting model. Replace its initial symmetry, cell and atom sites with those of your sample.
- **Load structure → From file…** imports a CIF or `.edi` structure file; **From online database…** searches COD or EasyDiffraction's collection, and **From web address…** loads the file at an address you paste.
- **Duplicate structure** copies the selected model. Link the copy to an experiment when you want it to contribute.

The **Modes** column says how each structure is described: a chip for each family of symmetry modes that supplies its values through mode amplitudes, or **none** for a structure described by its atom sites alone. Its menu switches each family; see [Mode types](mode-types.md).

The **Calculation** column sets where each structure's reflection intensities come from: **Rietveld**, the default, calculates them from the atoms; **Le Bail** and **Pawley** take them from the measured pattern, so a fit needs only the cell, peak profile, background and zero. A Pawley structure imported from FullProf with fixed relative intensities keeps them held, as F² without an s.u., and its phase scale can be fitted instead. Under Le Bail or Pawley the **Atom sites**, **Atomic displacement** and **Magnetic moments** groups are hidden. Their values stay in the structure and are back when you switch to Rietveld, which also gives the phase scale a new start. The column is disabled, with the reason in its tooltip, for a structure linked to a single-crystal or total-scattering experiment: only Rietveld applies there. **Undo** reverses a switch. See [calculation method](../../user-guide/analysis-workflow/structure.md#calculation-method).

Edit the name in the list or use the row's remove control. Removing a structure also removes its experiment links; **Undo** restores the change.

<!-- gui-guide:load-create-or-duplicate -->
<div class="gui-viewer" markdown="1">


=== ":ed-upload: Load structure"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Import the structure file for this example.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-structure-create.webp?v=400de3f489ab" data-gui-dark="e8d2a48d420e" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Load structure"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Load structure"><title>Load structure</title><defs><clipPath id="gui-clip-guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-load"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-structure-create.webp?v=400de3f489ab" data-gui-dark="e8d2a48d420e" width="1480" height="800" clip-path="url(#gui-clip-guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-load)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-load-1" data-gui-area="sidebar" data-gui-parts="[[1054.6666666666667,260,198.66666666666674,39]]" d="M1055.667 265.000 Q1055.667 261.000 1059.667 261.000 L1248.333 261.000 Q1252.333 261.000 1252.333 265.000 L1252.333 294.000 Q1252.333 298.000 1248.333 298.000 L1059.667 298.000 Q1055.667 298.000 1055.667 294.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[655.203125,0,72.25,77]]" d="M656.203 5.000 Q656.203 1.000 660.203 1.000 L722.453 1.000 Q726.453 1.000 726.453 5.000 L726.453 72.000 Q726.453 76.000 722.453 76.000 L660.203 76.000 Q656.203 76.000 656.203 72.000 Z" /></svg></a>

    </figure>

=== ":ed-add-an-item: Create structure"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Add a starting structure to edit.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-structure-create.webp?v=400de3f489ab" data-gui-dark="e8d2a48d420e" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Create structure"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Create structure"><title>Create structure</title><defs><clipPath id="gui-clip-guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-create"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-structure-create.webp?v=400de3f489ab" data-gui-dark="e8d2a48d420e" width="1480" height="800" clip-path="url(#gui-clip-guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-create)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-create-1" data-gui-area="sidebar" data-gui-parts="[[842,260,198.66666666666674,39]]" d="M843.000 265.000 Q843.000 261.000 847.000 261.000 L1035.667 261.000 Q1039.667 261.000 1039.667 265.000 L1039.667 294.000 Q1039.667 298.000 1035.667 298.000 L847.000 298.000 Q843.000 298.000 843.000 294.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[655.203125,0,72.25,77]]" d="M656.203 5.000 Q656.203 1.000 660.203 1.000 L722.453 1.000 Q726.453 1.000 726.453 5.000 L726.453 72.000 Q726.453 76.000 722.453 76.000 L660.203 76.000 Q656.203 76.000 656.203 72.000 Z" /></svg></a>

    </figure>

=== ":ed-duplicate-an-item: Duplicate structure"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Copy the selected structure.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-structure-create.webp?v=400de3f489ab" data-gui-dark="e8d2a48d420e" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Duplicate structure"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Duplicate structure"><title>Duplicate structure</title><defs><clipPath id="gui-clip-guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-duplicate"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-structure-create.webp?v=400de3f489ab" data-gui-dark="e8d2a48d420e" width="1480" height="800" clip-path="url(#gui-clip-guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-duplicate)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-structure-create-overview-structures-load-create-or-duplicate-0-structures-duplicate-1" data-gui-area="sidebar" data-gui-parts="[[1267.3333333333333,260,198.66666666666674,39]]" d="M1268.333 265.000 Q1268.333 261.000 1272.333 261.000 L1461.000 261.000 Q1465.000 261.000 1465.000 265.000 L1465.000 294.000 Q1465.000 298.000 1461.000 298.000 L1272.333 298.000 Q1268.333 298.000 1268.333 294.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[655.203125,0,72.25,77]]" d="M656.203 5.000 Q656.203 1.000 660.203 1.000 L722.453 1.000 Q726.453 1.000 726.453 5.000 L726.453 72.000 Q726.453 76.000 722.453 76.000 L660.203 76.000 Q656.203 76.000 656.203 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->
