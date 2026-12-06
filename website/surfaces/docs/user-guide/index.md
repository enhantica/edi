---
template: gui.html
html_title: "User guide: Foundations"
---

# Foundations

EasyDiffraction calculates diffraction patterns from crystallographic models and fits selected model parameters against measured observations. It helps you connect a proposed structure with experimental evidence and retain the choices behind the result. This guide explains the model and workflow shared by every interface.

## One product, several ways to work

The application provides a visual workspace in a browser or on a desktop. Python supports scripts and notebooks. The command line runs analyses declared by saved projects. These interfaces use the same project model and current diffraction engine.

Choose the interface that fits your task. A complete saved project lets you continue the analysis through another interface without rebuilding its scientific inputs by hand. Setup, available controls and file-writing behaviour are described in the respective interface sections.

<div class="ed-howto" markdown="1">
<table markdown="1">
<thead><tr><th>How you want to work</th><th>Start here</th><th>First fit</th></tr></thead>
<tbody markdown="1">
<tr markdown="1">
<td markdown="1">

Visually, in a browser or on your desktop

<!-- interface-preview:guide-application -->
<figure class="ed-interface-preview" data-interface-hero>
<a class="gui-image-link" href="../assets/gui/y2o3/13-analysis-basic.webp?v=ed8fa3db8bad" data-gui-dark="b96240b0bec6" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: EasyDiffraction graphical application"><svg class="gui-capture" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="EasyDiffraction graphical application"><title>EasyDiffraction graphical application</title><defs><clipPath id="interface-13-analysis-basic"><rect y="0" width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../assets/gui/y2o3/13-analysis-basic.webp?v=ed8fa3db8bad" data-gui-dark="b96240b0bec6" width="1480" height="800" clip-path="url(#interface-13-analysis-basic)" /><rect class="gui-image-frame" y="0" width="1480" height="800" rx="17.76" /></svg></a>
</figure>
<!-- /interface-preview -->

</td>
<td markdown="1">

[<span class="ed-interface-icons" aria-hidden="true">:ed-graphics:</span> <span class="ed-icon-text">Application</span>](../application/index.md){ .ed-interface-link .ed-icon-label }

</td>
<td markdown="1">

[Follow your first fit](../application/tutorials/lessons/3.3.md)

</td>
</tr>
<tr markdown="1">
<td markdown="1">

In a Python script or notebook

<!-- interface-preview:guide-python -->
<figure class="ed-interface-preview" data-interface-hero>
<a class="gui-image-link" href="../assets/interfaces/python-notebook.png?v=16291391468b" data-gui-dark="b2dfb6c39516" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: EasyDiffraction in a Jupyter notebook"><svg class="gui-capture" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="EasyDiffraction in a Jupyter notebook"><title>EasyDiffraction in a Jupyter notebook</title><defs><clipPath id="interface-python-notebook"><rect y="0" width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../assets/interfaces/python-notebook.png?v=16291391468b" data-gui-dark="b2dfb6c39516" width="1480" height="800" clip-path="url(#interface-python-notebook)" /><rect class="gui-image-frame" y="0" width="1480" height="800" rx="17.76" /></svg></a>
</figure>
<!-- /interface-preview -->

</td>
<td markdown="1">

[<span class="ed-interface-icons" aria-hidden="true">:simple-python:</span> <span class="ed-icon-text">Python</span>](../python/index.md){ .ed-interface-link .ed-icon-label }

</td>
<td markdown="1">

[Follow an example](../python/tutorials/index.md)

</td>
</tr>
<tr markdown="1">
<td markdown="1">

From a terminal or shell script

<!-- interface-preview:guide-cli -->
<figure class="ed-interface-preview" data-interface-hero>
<a class="gui-image-link" href="../assets/interfaces/command-line.png?v=dd64fb4c41ac" data-gui-dark="6bda2547ed87" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: EasyDiffraction command-line session"><svg class="gui-capture" viewBox="0 0 1402 703" width="1402" height="703" role="img" aria-label="EasyDiffraction command-line session"><title>EasyDiffraction command-line session</title><defs><clipPath id="interface-command-line"><rect y="0" width="1402" height="703" rx="16.824" /></clipPath></defs><image href="../assets/interfaces/command-line.png?v=dd64fb4c41ac" data-gui-dark="6bda2547ed87" width="1402" height="703" clip-path="url(#interface-command-line)" /><rect class="gui-image-frame" y="0" width="1402" height="703" rx="16.824" /></svg></a>
</figure>
<!-- /interface-preview -->

</td>
<td markdown="1">

[<span class="ed-interface-icons" aria-hidden="true">:fa5-terminal:</span> <span class="ed-icon-text">Command line</span>](../cli/index.md){ .ed-interface-link .ed-icon-label }

</td>
<td markdown="1">

[Follow an example](../cli/tutorials/index.md)

</td>
</tr>
</tbody>
</table>
</div>

## From a model to a result

A **structure** describes the crystalline material. An **experiment** describes how its pattern is measured or simulated, including instrumental effects and background. The **analysis** joins them: calculate a prediction, select parameters that may vary, and fit against observations when those observations are available.

[From measurement to analysis](concepts.md) explains where this analysis sits after acquisition and reduction.

## Follow the workflow

Each stage has its own page; the [analysis workflow](analysis-workflow/index.md) follows a project from its inputs to
an assessed result and a report.

<!-- workflow-diagram -->
<ol class="ed-workflow-diagram" aria-label="Analysis workflow">
<li><a href="analysis-workflow/project/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57866;</text></svg><span>Project</span></a></li>
<li><a href="analysis-workflow/structure/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57867;</text></svg><span>Structure</span></a></li>
<li><a href="analysis-workflow/experiment/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57868;</text></svg><span>Experiment</span></a></li>
<li><a href="analysis-workflow/analysis/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57869;</text></svg><span>Analysis</span></a></li>
<li><a href="analysis-workflow/report/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57870;</text></svg><span>Report</span></a></li>
</ol>
<!-- /workflow-diagram -->

## Start from a reproducible example

An example project includes structures, experiments and starting conditions together, and the [lessons](tutorials/index.md) start from them. Use an example that matches your intended measurement, and read its provenance and reference comparison before treating it as a template for new work.

For your own analysis, keep the source of the structure and data, the experimental conditions, the fitting choices and
the software version. A report tells others about the result; the saved project is what you reopen to continue.

## Understand the physics

[Physics](../physics/index.md) explains diffraction, scattering, peak profiles, fitting equations and conventions behind the calculations. [About](../about/index.md) covers the project, licensing, support and citation.
