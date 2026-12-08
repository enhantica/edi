---
template: gui.html
---

# :ed-project: Project

Use the application to open, save and export the complete analysis. The shared [Project](../../user-guide/analysis-workflow/project.md) stage explains what belongs in a project; [data formats](../../user-guide/data-formats.md) explains its folder and archive representations.

!!! note "Saving in the browser"

    Check the project location before closing the app. **In this browser only** means the project is in browser storage; use **Save project as…** to keep an external copy. [Browser-specific saving](../browser.md#open-and-save-files) explains folders, archives and downloads.

<!-- sidebar-groups -->
| Sidebar group | Tab | Experiment types |
| --- | --- | --- |
| <span class="ed-reference-icon" aria-hidden="true">&#57925;</span> [Get started](get-started.md) | Main | <a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> |
| <span class="ed-reference-icon" aria-hidden="true">&#57933;</span> [Examples](examples.md) | Main | <a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> |
| <span class="ed-reference-icon" aria-hidden="true">&#57934;</span> [Recent projects](recent-projects.md) | Main | <a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> |
| <span class="ed-reference-icon" aria-hidden="true">&#57935;</span> [Standard uncertainties](standard-uncertainties.md) | Extra | <a class="ed-tag ed-tag--technique" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--technique" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--technique" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--neutral" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> |
<!-- /sidebar-groups -->

## What is saved

Saving writes the project state and measured data, including the selected analysis settings. Values are rounded according to the project's precision and uncertainty policy. The open project is updated to those saved values and its calculated pattern and agreement factors are recalculated from them.

A report is separate: saving a project does not create a fresh report. Use [Save report](../report/index.md) to update a document you intend to share.

A project can read measured data from files outside its folder. On **Project → Settings**, expand **Data on save** to choose what a save does with them: copy every file into the project, keep linked files linked, or ask on every save. The choice is kept for this project's folder. Until you choose, a save copies the data when it is small (up to 20 files and 50 MB) and keeps larger data linked.

<!-- gui-guide:what-is-saved -->
<div class="gui-viewer" markdown="1">


=== ":ed-add-an-item: Create a new project"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Open the project-details form.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-project-actions.webp?v=21b2260a827d" data-gui-dark="78f8867f818c" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Create a new project"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Create a new project"><title>Create a new project</title><defs><clipPath id="gui-clip-guide-project-actions-overview-index-what-is-saved-0-project-create"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-project-actions.webp?v=21b2260a827d" data-gui-dark="78f8867f818c" width="1480" height="800" clip-path="url(#gui-clip-guide-project-actions-overview-index-what-is-saved-0-project-create)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-project-actions-overview-index-what-is-saved-0-project-create-1" data-gui-area="sidebar" data-gui-parts="[[754,168,228,39]]" d="M755.000 173.000 Q755.000 169.000 759.000 169.000 L977.000 169.000 Q981.000 169.000 981.000 173.000 L981.000 202.000 Q981.000 206.000 977.000 206.000 L759.000 206.000 Q755.000 206.000 755.000 202.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

=== ":ed-upload: Load project"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Create, load or save a project.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-project-actions.webp?v=21b2260a827d" data-gui-dark="78f8867f818c" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Load project"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Load project"><title>Load project</title><defs><clipPath id="gui-clip-guide-project-actions-overview-index-what-is-saved-0-project-load"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-project-actions.webp?v=21b2260a827d" data-gui-dark="78f8867f818c" width="1480" height="800" clip-path="url(#gui-clip-guide-project-actions-overview-index-what-is-saved-0-project-load)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-project-actions-overview-index-what-is-saved-0-project-load-1" data-gui-area="sidebar" data-gui-parts="[[996,168,228,39]]" d="M997.000 173.000 Q997.000 169.000 1001.000 169.000 L1219.000 169.000 Q1223.000 169.000 1223.000 173.000 L1223.000 202.000 Q1223.000 206.000 1219.000 206.000 L1001.000 206.000 Q997.000 206.000 997.000 202.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

=== ":ed-save-project-as: Save project as"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Create, load or save a project.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-project-actions.webp?v=21b2260a827d" data-gui-dark="78f8867f818c" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Save project as"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Save project as"><title>Save project as</title><defs><clipPath id="gui-clip-guide-project-actions-overview-index-what-is-saved-0-project-saveAs"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-project-actions.webp?v=21b2260a827d" data-gui-dark="78f8867f818c" width="1480" height="800" clip-path="url(#gui-clip-guide-project-actions-overview-index-what-is-saved-0-project-saveAs)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-project-actions-overview-index-what-is-saved-0-project-saveAs-1" data-gui-area="sidebar" data-gui-parts="[[1238,168,228,39]]" d="M1239.000 173.000 Q1239.000 169.000 1243.000 169.000 L1461.000 169.000 Q1465.000 169.000 1465.000 173.000 L1465.000 202.000 Q1465.000 206.000 1461.000 206.000 L1243.000 206.000 Q1239.000 206.000 1239.000 202.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->

## Browser file handling

| Browser workflow | What Save does | How to keep a separate copy |
| --- | --- | --- |
| Chrome or Edge, project opened from a selected folder or archive | Writes back to that selected location when access is available | **Save project as…** chooses a folder or archive |
| Firefox or Safari | Saves the browser-held project | **Save project as…** downloads a zip copy |
| An example or new project in any browser | Initially keeps the project in browser storage | **Save project as…** exports a zip copy |
| A private window without persistent storage | The project may exist only in the current tab | Export with **Save project as…** before closing |

The location **In this browser only** means that browser storage is holding your project. Browsers can clear that storage; keep a copy on your computer for work you need to retain.

<!-- gui-guide:browser-file-handling -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Open a project folder or archive, or import one from another program.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-project-open.webp?v=90f0bfd7d07e" data-gui-dark="2bfc6515d21c" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: project.load.menu"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="project.load.menu"><title>project.load.menu</title><defs><clipPath id="gui-clip-guide-project-open-overview-index-browser-file-handling-0-project-load-menu"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-project-open.webp?v=90f0bfd7d07e" data-gui-dark="2bfc6515d21c" width="1480" height="800" clip-path="url(#gui-clip-guide-project-open-overview-index-browser-file-handling-0-project-load-menu)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-project-open-overview-index-browser-file-handling-0-project-load-menu-1" data-gui-area="sidebar" data-gui-parts="[[996,215,316.8125,250.10000000000002]]" d="M997.000 220.000 Q997.000 216.000 1001.000 216.000 L1307.812 216.000 Q1311.812 216.000 1311.812 220.000 L1311.812 460.100 Q1311.812 464.100 1307.812 464.100 L1001.000 464.100 Q997.000 464.100 997.000 460.100 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->

## Move to another interface

Open the saved folder, `project.edi` or archive from [<span class="ed-interface-icons" aria-hidden="true">:simple-python:</span> <span class="ed-icon-text">Python</span>](../../python/index.md){ .ed-interface-link .ed-icon-label } or [<span class="ed-interface-icons" aria-hidden="true">:fa5-terminal:</span> <span class="ed-icon-text">the Command line</span>](../../cli/index.md){ .ed-interface-link .ed-icon-label }. The shared [project concepts](../../user-guide/analysis-workflow/project.md) explain what those interfaces read.

<!-- gui-guide:move-to-another-interface -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Save as an EasyDiffraction folder or .zip, or export a copy.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-project-save.webp?v=c5db6547ad35" data-gui-dark="224c49ec64ee" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: project.saveAs.menu"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="project.saveAs.menu"><title>project.saveAs.menu</title><defs><clipPath id="gui-clip-guide-project-save-overview-index-move-to-another-interface-0-project-saveAs-menu"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-project-save.webp?v=c5db6547ad35" data-gui-dark="224c49ec64ee" width="1480" height="800" clip-path="url(#gui-clip-guide-project-save-overview-index-move-to-another-interface-0-project-saveAs-menu)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-project-save-overview-index-move-to-another-interface-0-project-saveAs-menu-1" data-gui-area="sidebar" data-gui-parts="[[1188.28125,215,284.71875,250.10000000000002]]" d="M1189.281 220.000 Q1189.281 216.000 1193.281 216.000 L1468.000 216.000 Q1472.000 216.000 1472.000 220.000 L1472.000 460.100 Q1472.000 464.100 1468.000 464.100 L1193.281 464.100 Q1189.281 464.100 1189.281 460.100 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
