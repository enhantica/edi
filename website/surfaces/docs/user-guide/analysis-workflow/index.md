# Analysis workflow

A complete EasyDiffraction analysis connects the model of a sample with an experiment and keeps the decisions that produced the result. Follow these stages in any interface.

<!-- workflow-diagram -->
<ol class="ed-workflow-diagram" aria-label="Analysis workflow">
<li><a href="project/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57866;</text></svg><span>Project</span></a></li>
<li><a href="structure/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57867;</text></svg><span>Structure</span></a></li>
<li><a href="experiment/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57868;</text></svg><span>Experiment</span></a></li>
<li><a href="analysis/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57869;</text></svg><span>Analysis</span></a></li>
<li><a href="report/"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true"><text class="ed-font-glyph ed-icon ed-solid" x="0" y="21">&#57870;</text></svg><span>Report</span></a></li>
</ol>
<!-- /workflow-diagram -->

<div class="ed-workflow-stage-table" markdown="1">

| Stage | Scientific task | Ready to continue when… |
| --- | --- | --- |
| [<span class="ed-icon-label"><span class="ed-icon-group" aria-hidden="true">:fa5-archive:</span><span class="ed-icon-text">Project</span></span>](project.md) | Organise the analysis, inputs and provenance | You can identify the measurement, model and starting conditions |
| [<span class="ed-icon-label"><span class="ed-icon-group" aria-hidden="true">:fa5-layer-group:</span><span class="ed-icon-text">Structure</span></span>](structure.md) | Describe the crystalline phase or phases | Symmetry, cell and atom sites represent your intended sample model |
| [<span class="ed-icon-label"><span class="ed-icon-group" aria-hidden="true">:fa5-microscope:</span><span class="ed-icon-text">Experiment</span></span>](experiment.md) | Describe the observations and how they are calculated | Data or a simulation range, instrument, profile, background and structure links are consistent |
| [<span class="ed-icon-label"><span class="ed-icon-group" aria-hidden="true">:fa5-calculator:</span><span class="ed-icon-text">Analysis</span></span>](analysis.md) | Calculate, fit and assess | The result has been inspected against the observations and physical model |
| [<span class="ed-icon-label"><span class="ed-icon-group" aria-hidden="true">:fa5-clipboard-list:</span><span class="ed-icon-text">Report</span></span>](report.md) | Communicate and retain the result | The report matches the saved model and the complete project is retained |

</div>

## Choose how to carry it out

| Interface | What its section provides |
| --- | --- |
| [<span class="ed-interface-icons" aria-hidden="true">:ed-graphics:</span> <span class="ed-icon-text">Application</span>](../../application/index.md){ .ed-interface-link .ed-icon-label } | Workspace, imports, parameter controls, fit progress and visual inspection |
| [<span class="ed-interface-icons" aria-hidden="true">:simple-python:</span> <span class="ed-icon-text">Python</span>](../../python/index.md){ .ed-interface-link .ed-icon-label } | Project objects, parameter access, analysis calls and result objects |
| [<span class="ed-interface-icons" aria-hidden="true">:fa5-terminal:</span> <span class="ed-icon-text">Command line</span>](../../cli/index.md){ .ed-interface-link .ed-icon-label } | Commands for saved projects, output options and automation |

The scientific explanations belong here; the interface pages link back to them as needed.
