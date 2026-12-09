---
category_glyph: "\uf00b"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#61451;</span> Parameters

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose independent parameters

On **Analysis → Main**, use the table filters to find a parameter. Edit its value and use the **free** checkbox to choose whether it may vary. The checkbox is disabled when a fit cannot vary the value, because it describes the setup, symmetry or a constraint sets it, the fit's data cannot determine it, or the calculation has no derivative for it yet. Hover over it to see which.

The displayed minimum and maximum describe admissible model values. See [parameters](../../user-guide/parameters.md) and [fit a pattern](index.md#choose-free-parameters).

Le Bail and Pawley intensities have no rows here; the Experiment page's **Reflections** table shows them, fitted Pawley intensities with their s.u. A fit frees every Pawley intensity of a structure in an experiment, unless all of them are held, as for a FullProf phase with fixed relative intensities: then they stay held and the link's **Scale** row can be fitted. The status bar names the intensities after its parameter count, for example "27 in this fit (25 free, 2 fixed) + 247 intensities". While a structure is Le Bail or Pawley, the table leaves out its atom sites, coordinates, occupancies, displacements and moments, and a link scale the fit does not use; their values and free marks stay in the project and come back when you switch to Rietveld.

<!-- gui-guide:choose-independent-parameters -->
<div class="gui-viewer" markdown="1">


=== "Main workspace"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Inspect the analysis view here. Its content changes with the active page and selection.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/13-analysis-basic.webp?v=78c09a336e87" data-gui-dark="8b3281df7e6f" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Main workspace"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Main workspace"><title>Main workspace</title><defs><clipPath id="gui-clip-13-analysis-basic-overview-parameters-choose-independent-parameters-0-workflow-analysis-mainContent"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/13-analysis-basic.webp?v=78c09a336e87" data-gui-dark="8b3281df7e6f" width="1480" height="800" clip-path="url(#gui-clip-13-analysis-basic-overview-parameters-choose-independent-parameters-0-workflow-analysis-mainContent)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="13-analysis-basic-overview-parameters-choose-independent-parameters-0-workflow-analysis-mainContent-1" data-gui-area="main" data-gui-parts="[[0,77,740,681]]" d="M1.000 82.000 Q1.000 78.000 5.000 78.000 L735.000 78.000 Q739.000 78.000 739.000 82.000 L739.000 753.000 Q739.000 757.000 735.000 757.000 L5.000 757.000 Q1.000 757.000 1.000 753.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

    </figure>

=== "Sidebar"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Use the enabled Main, Extra, Text and Settings tabs to inspect and edit this page.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/13-analysis-basic.webp?v=78c09a336e87" data-gui-dark="8b3281df7e6f" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Sidebar"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Sidebar"><title>Sidebar</title><defs><clipPath id="gui-clip-13-analysis-basic-overview-parameters-choose-independent-parameters-0-workflow-analysis-manualSidebar"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/13-analysis-basic.webp?v=78c09a336e87" data-gui-dark="8b3281df7e6f" width="1480" height="800" clip-path="url(#gui-clip-13-analysis-basic-overview-parameters-choose-independent-parameters-0-workflow-analysis-manualSidebar)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="13-analysis-basic-overview-parameters-choose-independent-parameters-0-workflow-analysis-manualSidebar-1" data-gui-area="sidebar" data-gui-parts="[[740,119,740,639],[740,77,69.515625,42]]" d="M741.000 124.000 Q741.000 120.000 741.000 116.000 L741.000 82.000 Q741.000 78.000 745.000 78.000 L804.516 78.000 Q808.516 78.000 808.516 82.000 L808.516 116.000 Q808.516 120.000 812.516 120.000 L1475.000 120.000 Q1479.000 120.000 1479.000 124.000 L1479.000 753.000 Q1479.000 757.000 1475.000 757.000 L745.000 757.000 Q741.000 757.000 741.000 753.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

    </figure>

=== "Status bar"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Read project counts, messages, calculation and fitting state here.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/13-analysis-basic.webp?v=78c09a336e87" data-gui-dark="8b3281df7e6f" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Status bar"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Status bar"><title>Status bar</title><defs><clipPath id="gui-clip-13-analysis-basic-overview-parameters-choose-independent-parameters-0-statusBar"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/13-analysis-basic.webp?v=78c09a336e87" data-gui-dark="8b3281df7e6f" width="1480" height="800" clip-path="url(#gui-clip-13-analysis-basic-overview-parameters-choose-independent-parameters-0-statusBar)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="13-analysis-basic-overview-parameters-choose-independent-parameters-0-statusBar-1" data-gui-area="status" data-gui-parts="[[0,758,1480,42]]" d="M1.000 763.000 Q1.000 759.000 5.000 759.000 L1475.000 759.000 Q1479.000 759.000 1479.000 763.000 L1479.000 795.000 Q1479.000 799.000 1475.000 799.000 L5.000 799.000 Q1.000 799.000 1.000 795.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->
