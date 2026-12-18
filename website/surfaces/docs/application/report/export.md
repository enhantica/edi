---
category_glyph: "\ue278"
template: gui.html
---

# <span class="ed-reference-icon" aria-hidden="true">&#57976;</span> Export

<!-- group-tags -->
<p class="ed-group-tags"><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a></p>
<!-- /group-tags -->

## Choose output formats

| Format | Use it for |
| --- | --- |
| HTML | An interactive document with pattern zoom, hover and structure controls |
| PDF | A paginated document with static figures |
| CIF | A crystallographic report with the fit result and a data block for each structure and experiment, every item under its official CIF name |

The HTML export option can embed the chart libraries for offline use. Without embedding, the document loads those libraries from the web when opened.

The PDF uses A4 pages and light-colour figures. The application writes PDF; Python and Command line report generation share the report model and settings but do not write that application PDF.

<!-- gui-guide:choose-output-formats -->
<div class="gui-viewer" markdown="1">


=== "HTML report"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Select an HTML document.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: HTML report"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="HTML report"><title>HTML report</title><defs><clipPath id="gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-writesHtml"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" width="1480" height="800" clip-path="url(#gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-writesHtml)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-report-export-overview-export-choose-output-formats-0-report-writesHtml-1" data-gui-area="sidebar" data-gui-parts="[[846,217,70.46875,21]]" d="M847.000 222.000 Q847.000 218.000 851.000 218.000 L911.469 218.000 Q915.469 218.000 915.469 222.000 L915.469 233.000 Q915.469 237.000 911.469 237.000 L851.000 237.000 Q847.000 237.000 847.000 233.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[880.203125,0,58.25,77]]" d="M881.203 5.000 Q881.203 1.000 885.203 1.000 L933.453 1.000 Q937.453 1.000 937.453 5.000 L937.453 72.000 Q937.453 76.000 933.453 76.000 L885.203 76.000 Q881.203 76.000 881.203 72.000 Z" /></svg></a>

    </figure>

=== "PDF report"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Select a PDF document.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: PDF report"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="PDF report"><title>PDF report</title><defs><clipPath id="gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-writesPdf"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" width="1480" height="800" clip-path="url(#gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-writesPdf)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-report-export-overview-export-choose-output-formats-0-report-writesPdf-1" data-gui-area="sidebar" data-gui-parts="[[846,266,70.46875,21]]" d="M847.000 271.000 Q847.000 267.000 851.000 267.000 L911.469 267.000 Q915.469 267.000 915.469 271.000 L915.469 282.000 Q915.469 286.000 911.469 286.000 L851.000 286.000 Q847.000 286.000 847.000 282.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[880.203125,0,58.25,77]]" d="M881.203 5.000 Q881.203 1.000 885.203 1.000 L933.453 1.000 Q937.453 1.000 937.453 5.000 L937.453 72.000 Q937.453 76.000 933.453 76.000 L885.203 76.000 Q881.203 76.000 881.203 72.000 Z" /></svg></a>

    </figure>

=== "CIF report"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Select a crystallographic report.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: CIF report"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="CIF report"><title>CIF report</title><defs><clipPath id="gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-writesCif"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" width="1480" height="800" clip-path="url(#gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-writesCif)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-report-export-overview-export-choose-output-formats-0-report-writesCif-1" data-gui-area="sidebar" data-gui-parts="[[846,315,70.46875,21]]" d="M847.000 320.000 Q847.000 316.000 851.000 316.000 L911.469 316.000 Q915.469 316.000 915.469 320.000 L915.469 331.000 Q915.469 335.000 911.469 335.000 L851.000 335.000 Q847.000 335.000 847.000 331.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[880.203125,0,58.25,77]]" d="M881.203 5.000 Q881.203 1.000 885.203 1.000 L933.453 1.000 Q937.453 1.000 937.453 5.000 L937.453 72.000 Q937.453 76.000 933.453 76.000 L885.203 76.000 Q881.203 76.000 881.203 72.000 Z" /></svg></a>

    </figure>

=== ":ed-download: Save report"

    <figure class="gui-figure" data-gui-figure>
    <p class="gui-view-description">Write the selected report formats.</p>
    <a class="gui-image-link" href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Save report"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Save report"><title>Save report</title><defs><clipPath id="gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-save"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-report-export.webp?v=120d14f77c48" data-gui-dark="4082833dd185" width="1480" height="800" clip-path="url(#gui-clip-guide-report-export-overview-export-choose-output-formats-0-report-save)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-report-export-overview-export-choose-output-formats-0-report-save-1" data-gui-area="sidebar" data-gui-parts="[[846,357,620,39]]" d="M847.000 362.000 Q847.000 358.000 851.000 358.000 L1461.000 358.000 Q1465.000 358.000 1465.000 362.000 L1465.000 391.000 Q1465.000 395.000 1461.000 395.000 L851.000 395.000 Q847.000 395.000 847.000 391.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[880.203125,0,58.25,77]]" d="M881.203 5.000 Q881.203 1.000 885.203 1.000 L933.453 1.000 Q937.453 1.000 937.453 5.000 L937.453 72.000 Q937.453 76.000 933.453 76.000 L885.203 76.000 Q881.203 76.000 881.203 72.000 Z" /></svg></a>

    </figure>

</div>
<!-- /gui-guide -->

## Save the report

Select the desired formats in **Export**, then choose **Save report**. The files are written to the project's `reports/` folder, inside the zip when the project is a zip archive. An example or a read-only archive cannot be written back, so the desktop app first asks where to save the project, then saves the report there. The web app also downloads the report files, as one file or one zip of them.

Turning off a format leaves any previously saved file in place; it does not delete it.

<!-- gui-guide:save-the-report -->
<div class="gui-viewer" markdown="1">

<figure class="gui-figure" data-gui-figure>
<p class="gui-view-description">Review the saved report status.</p>
<a class="gui-image-link" href="../../assets/gui/y2o3/guide-report-saved.webp?v=88ffb46982d3" data-gui-dark="b740584bce55" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Export"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Export"><title>Export</title><defs><clipPath id="gui-clip-guide-report-saved-overview-export-save-the-report-0-group-reportExport"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/y2o3/guide-report-saved.webp?v=88ffb46982d3" data-gui-dark="b740584bce55" width="1480" height="800" clip-path="url(#gui-clip-guide-report-saved-overview-export-save-the-report-0-group-reportExport)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="guide-report-saved-overview-export-save-the-report-0-group-reportExport-1" data-gui-area="sidebar" data-gui-parts="[[832,161,648,249]]" d="M833.000 166.000 Q833.000 162.000 837.000 162.000 L1475.000 162.000 Q1479.000 162.000 1479.000 166.000 L1479.000 405.000 Q1479.000 409.000 1475.000 409.000 L837.000 409.000 Q833.000 409.000 833.000 405.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[880.203125,0,58.25,77]]" d="M881.203 5.000 Q881.203 1.000 885.203 1.000 L933.453 1.000 Q937.453 1.000 937.453 5.000 L937.453 72.000 Q937.453 76.000 933.453 76.000 L885.203 76.000 Q881.203 76.000 881.203 72.000 Z" /></svg></a>

</figure>

</div>
<!-- /gui-guide -->
