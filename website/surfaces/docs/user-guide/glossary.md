---
icon: fa5/book
---

# Glossary

These terms are shared by the application, Python library and command line. The interface changes how you work with them, rather than changing their scientific meaning.

## Project and model

| Term | Meaning |
| --- | --- |
| Project | The complete analysis: structures, experiments, data, analysis settings and saved results. A project can be kept as a folder or a `.zip` archive. |
| Structure | A crystallographic model of a phase, including its space group, unit cell and atom sites. |
| Experiment | The observation or simulation associated with an instrument model, profile, background and contributing structures. |
| Parameter | A model quantity such as a cell length, atom coordinate, scale or profile coefficient. Any such parameter may be free or fixed. |
| Constraint | A declared relationship that reduces independent freedom between model quantities. A tied value is not another independently fitted parameter. |

## Experiment types and labels

These coloured labels mark the attributes of a measurement. They are generated from the experiment registry and shared by the app, the example catalogue and the guides.

<!-- experiment-type-tables -->
An experiment combines one label from each family below. For example, the first fitting is <a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> <a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> <a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a>. Choose the measurement type before loading data; a listed attribute does not imply every combination is available.

### Model

| Label | Meaning |
| --- | --- |
| <span id="atom-based"></span><a class="ed-tag ed-tag--structure" data-ed-tag="model" data-ed-token="atom" href="../user-guide/glossary/#atom-based" title="Atom-based structure">atom</a> | The structure is described by its atoms. |
| <span id="mode-based"></span><a class="ed-tag ed-tag--structure ed-tag--outlined" data-ed-tag="model" data-ed-token="mode" href="../user-guide/glossary/#mode-based" title="Mode-based structure">mode</a> | The structure is described by symmetry-mode amplitudes from a parent structure. |
| <span id="atom-and-mode-based"></span><a class="ed-tag ed-tag--structure ed-tag--outlined" data-ed-tag="model" data-ed-token="atom/mode" href="../user-guide/glossary/#atom-and-mode-based" title="Atom- and mode-based structures">atom/mode</a> | Structures of both kinds in one project. |

### Structure

| Label | Meaning |
| --- | --- |
| <span id="crystal-structure"></span><a class="ed-tag ed-tag--structure" data-ed-tag="structure" data-ed-token="crystal" href="../user-guide/glossary/#crystal-structure" title="Crystal structure"><span class="ed-reference-icon" aria-hidden="true"></span>crystal</a> | Atoms, their positions and displacements in the unit cell. |
| <span id="magnetic-structure"></span><a class="ed-tag ed-tag--structure ed-tag--outlined" data-ed-tag="structure" data-ed-token="magnetic" href="../user-guide/glossary/#magnetic-structure" title="Magnetic structure"><span class="ed-reference-icon" aria-hidden="true"></span>magnetic</a> | A crystal structure whose magnetic atoms also carry moments, related by magnetic symmetry. |

### Calculation

| Label | Meaning |
| --- | --- |
| <span id="rietveld"></span><a class="ed-tag ed-tag--structure" data-ed-tag="calculation" data-ed-token="rietveld" href="../user-guide/glossary/#rietveld" title="Rietveld calculation">Rietveld</a> | Reflection intensities calculated from the structure. |
| <span id="le-bail"></span><a class="ed-tag ed-tag--structure ed-tag--outlined" data-ed-tag="calculation" data-ed-token="le bail" href="../user-guide/glossary/#le-bail" title="Le Bail fit of the intensities">Le Bail</a> | Reflection intensities fitted freely, iterated from the observed pattern. |
| <span id="pawley"></span><a class="ed-tag ed-tag--structure ed-tag--outlined" data-ed-tag="calculation" data-ed-token="pawley" href="../user-guide/glossary/#pawley" title="Pawley fit of the intensities">Pawley</a> | Reflection intensities fitted freely as parameters. |

### Symmetry modes

| Label | Meaning |
| --- | --- |
| <span id="no-symmetry-modes"></span><a class="ed-tag ed-tag--structure" data-ed-tag="modes" data-ed-token="none" href="../user-guide/glossary/#no-symmetry-modes" title="No symmetry modes">none</a> | No symmetry modes |
| <span id="displacive-modes"></span><a class="ed-tag ed-tag--structure" data-ed-tag="modes" data-ed-token="displ" href="../user-guide/glossary/#displacive-modes" title="Displacive modes">displ</a> | Displacive modes |
| <span id="occupancy-modes"></span><a class="ed-tag ed-tag--structure" data-ed-tag="modes" data-ed-token="occ" href="../user-guide/glossary/#occupancy-modes" title="Occupancy modes">occ</a> | Occupancy modes |
| <span id="strain-modes"></span><a class="ed-tag ed-tag--structure" data-ed-tag="modes" data-ed-token="strain" href="../user-guide/glossary/#strain-modes" title="Strain modes">strain</a> | Strain modes |
| <span id="magnetic-modes"></span><a class="ed-tag ed-tag--structure" data-ed-tag="modes" data-ed-token="mag" href="../user-guide/glossary/#magnetic-modes" title="Magnetic modes">mag</a> | Magnetic modes |

### Sample form

| Label | Meaning |
| --- | --- |
| <span id="powder-diffraction"></span><a class="ed-tag ed-tag--type" data-ed-tag="sampleForm" data-ed-token="powder" href="../user-guide/glossary/#powder-diffraction" title="Powder diffraction">pd</a> | Diffraction from many crystallite orientations, usually measured as an intensity profile. |
| <span id="single-crystal-diffraction"></span><a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="sampleForm" data-ed-token="single crystal" href="../user-guide/glossary/#single-crystal-diffraction" title="Single-crystal diffraction">sc</a> | Diffraction from an oriented crystal, measured as individual reflection intensities. |

### Probe

| Label | Meaning |
| --- | --- |
| <span id="neutron-diffraction"></span><a class="ed-tag ed-tag--type" data-ed-tag="probe" data-ed-token="neutron" href="../user-guide/glossary/#neutron-diffraction" title="Neutron diffraction">neut</a> | Diffraction using neutrons; nuclear scattering and, where modelled, magnetic scattering contribute. |
| <span id="x-ray-diffraction"></span><a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="probe" data-ed-token="x-ray" href="../user-guide/glossary/#x-ray-diffraction" title="X-ray diffraction">xray</a> | Diffraction using X-rays; the scattering model depends on the electron distribution. |

### Beam mode

| Label | Meaning |
| --- | --- |
| <span id="constant-wavelength"></span><a class="ed-tag ed-tag--type" data-ed-tag="beamMode" data-ed-token="constant wavelength" href="../user-guide/glossary/#constant-wavelength" title="Constant wavelength">cwl</a> | A specified incident wavelength; powder patterns are commonly expressed against 2θ. |
| <span id="time-of-flight"></span><a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="beamMode" data-ed-token="time-of-flight" href="../user-guide/glossary/#time-of-flight" title="Time of flight">tof</a> | Neutron wavelengths are separated by arrival time. Calibration relates flight time to diffraction geometry. |

### Scattering type

| Label | Meaning |
| --- | --- |
| <span id="bragg-diffraction"></span><a class="ed-tag ed-tag--type" data-ed-tag="scatteringType" data-ed-token="bragg" href="../user-guide/glossary/#bragg-diffraction" title="Bragg diffraction">Bragg</a> | Model the crystalline contribution from lattice reflections. |
| <span id="total-scattering"></span><a class="ed-tag ed-tag--type ed-tag--outlined" data-ed-tag="scatteringType" data-ed-token="total" href="../user-guide/glossary/#total-scattering" title="Total scattering">total</a> | Bragg and diffuse scattering together, as a pair distribution function uses. |

### Dimensionality

| Label | Meaning |
| --- | --- |
| <span id="one-dimensional-pattern"></span><a class="ed-tag ed-tag--type" data-ed-tag="dimensionality" data-ed-token="1d" href="../user-guide/glossary/#one-dimensional-pattern" title="One-dimensional pattern">1d</a> | One-dimensional pattern |

### Neutron polarisation

| Label | Meaning |
| --- | --- |
| <span id="unpolarised-neutrons"></span><a class="ed-tag ed-tag--type" data-ed-tag="polarisation" data-ed-token="unpolarised" href="../user-guide/glossary/#unpolarised-neutrons" title="Unpolarised neutrons">unpol</a> | Unpolarised neutrons |

### Purpose

| Label | Meaning |
| --- | --- |
| <span id="fitting"></span><a class="ed-tag ed-tag--workflow" data-ed-tag="purpose" data-ed-token="fitting" href="../user-guide/glossary/#fitting" title="Fitting measured data"><span class="ed-reference-icon" aria-hidden="true"></span>fitting</a> | Compare a calculated model with measured intensities and fit its parameters. |
| <span id="simulation"></span><a class="ed-tag ed-tag--workflow ed-tag--outlined" data-ed-tag="purpose" data-ed-token="simulation" href="../user-guide/glossary/#simulation" title="Calculation without measured data"><span class="ed-reference-icon" aria-hidden="true"></span>simulation</a> | Calculate the pattern from the current model without measured intensities. |

### Fitting mode

| Label | Meaning |
| --- | --- |
| <span id="single-fit"></span><a class="ed-tag ed-tag--workflow" data-ed-tag="fittingMode" data-ed-token="single" href="../user-guide/glossary/#single-fit" title="Fit one dataset"><span class="ed-reference-icon" aria-hidden="true"></span>single</a> | Fit one experiment. |
| <span id="joint-fit"></span><a class="ed-tag ed-tag--workflow ed-tag--outlined" data-ed-tag="fittingMode" data-ed-token="joint" href="../user-guide/glossary/#joint-fit" title="Fit several datasets together"><span class="ed-reference-icon" aria-hidden="true"></span>joint</a> | Fit several experiments together with shared model quantities. |
| <span id="sequential-fit"></span><a class="ed-tag ed-tag--workflow ed-tag--outlined" data-ed-tag="fittingMode" data-ed-token="sequential" href="../user-guide/glossary/#sequential-fit" title="Fit a scan using the preceding result"><span class="ed-reference-icon" aria-hidden="true"></span>sequential</a> | Fit a scan in order, using the preceding result as the next starting point. |
| <span id="independent-fit"></span><a class="ed-tag ed-tag--workflow ed-tag--outlined" data-ed-tag="fittingMode" data-ed-token="independent" href="../user-guide/glossary/#independent-fit" title="Fit a scan from common starting values"><span class="ed-reference-icon" aria-hidden="true"></span>independent</a> | Fit each dataset from the same starting model. |

### Interface

| Label | Meaning |
| --- | --- |
| <span id="ai-assistant"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="interface" data-ed-token="assistant" href="../user-guide/glossary/#ai-assistant" title="Uses an AI assistant"><span class="ed-reference-icon" aria-hidden="true"></span>AI</a> | An assistant such as ChatGPT or Claude sets up and fits the project from your request. |
| <span id="app-interface"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="interface" data-ed-token="app" href="../user-guide/glossary/#app-interface" title="Runs in the app">App</a> | Runs in the app |
| <span id="python-interface"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="interface" data-ed-token="python" href="../user-guide/glossary/#python-interface" title="Runs in Python">Python</a> | Runs in Python |
| <span id="command-line-interface"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="interface" data-ed-token="cli" href="../user-guide/glossary/#command-line-interface" title="Runs on the command line">Command line</a> | Runs on the command line |

### Lesson level

| Label | Meaning |
| --- | --- |
| <span id="beginner"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="level" data-ed-token="Beginner" href="../user-guide/glossary/#beginner" title="A first lesson, no experience needed">Beginner</a> | A first lesson, no experience needed |
| <span id="intermediate"></span><a class="ed-tag ed-tag--neutral ed-tag--outlined" data-ed-tag="level" data-ed-token="Intermediate" href="../user-guide/glossary/#intermediate" title="Builds on the beginner lessons">Intermediate</a> | Builds on the beginner lessons |
| <span id="advanced"></span><a class="ed-tag ed-tag--neutral ed-tag--outlined" data-ed-tag="level" data-ed-token="Advanced" href="../user-guide/glossary/#advanced" title="Builds on the intermediate lessons">Advanced</a> | Builds on the intermediate lessons |

### Lesson topic

| Label | Meaning |
| --- | --- |
| <span id="topic-getting-started"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="topic" data-ed-token="Getting started" href="../user-guide/glossary/#topic-getting-started" title="Open, save and calculate a first project">Getting started</a> | Open, save and calculate a first project |
| <span id="topic-structures"></span><a class="ed-tag ed-tag--structure" data-ed-tag="topic" data-ed-token="Structures" href="../user-guide/glossary/#topic-structures" title="Build and load crystal structures">Structures</a> | Build and load crystal structures |
| <span id="topic-powder-diffraction"></span><a class="ed-tag ed-tag--type" data-ed-tag="topic" data-ed-token="Powder diffraction" href="../user-guide/glossary/#topic-powder-diffraction" title="Fit powder patterns">Powder diffraction</a> | Fit powder patterns |
| <span id="topic-single-crystal-diffraction"></span><a class="ed-tag ed-tag--type" data-ed-tag="topic" data-ed-token="Single-crystal diffraction" href="../user-guide/glossary/#topic-single-crystal-diffraction" title="Fit single-crystal reflections">Single-crystal diffraction</a> | Fit single-crystal reflections |
| <span id="topic-magnetic-structures"></span><a class="ed-tag ed-tag--structure" data-ed-tag="topic" data-ed-token="Magnetic structures" href="../user-guide/glossary/#topic-magnetic-structures" title="Find and fit magnetic structures">Magnetic structures</a> | Find and fit magnetic structures |
| <span id="topic-several-phases-and-datasets"></span><a class="ed-tag ed-tag--workflow" data-ed-tag="topic" data-ed-token="Several phases and datasets" href="../user-guide/glossary/#topic-several-phases-and-datasets" title="Fit several phases, banks or measurements">Several phases and datasets</a> | Fit several phases, banks or measurements |
| <span id="topic-ai-assistant"></span><a class="ed-tag ed-tag--neutral" data-ed-tag="topic" data-ed-token="AI assistant" href="../user-guide/glossary/#topic-ai-assistant" title="Fit with an AI assistant">AI assistant</a> | Fit with an AI assistant |

### Every experiment type

| Label | Meaning |
| --- | --- |
| <span id="all-experiment-types"></span><a class="ed-tag ed-tag--type" data-ed-tag="all" data-ed-token="types" href="../user-guide/glossary/#all-experiment-types" title="Applies to every experiment type">All types</a> | Applies to every experiment type |
<!-- /experiment-type-tables -->

## Analysis

| Term | Meaning |
| --- | --- |
| Calculation or simulation | Evaluation of the model with its present parameter values. A simulation may use a calculation range without measured observations. |
| Fit | Optimisation of the chosen free parameters against measured observations. |
| Residual | The difference between observed and calculated signal. Its pattern can reveal systematic disagreement that a single agreement factor hides. |
| Standard uncertainty | The uncertainty reported with an estimated parameter or observation. A fitted uncertainty reflects the assumptions of the fit, rather than every possible systematic error. |

## Patterns and crystallographic quantities

| Term | Meaning |
| --- | --- |
| Reflection | Diffraction associated with a set of lattice planes. A Bragg-position mark indicates where that reflection is expected in the pattern. |
| Background | The slowly varying contribution under diffraction peaks, represented by the background model chosen for the experiment. |
| Unit cell | The repeating geometry described by cell lengths and angles. |
| Fractional coordinates | A position expressed relative to the unit cell. |
| Space group | The crystallographic symmetry. Its setting identifies the coordinate convention used to describe that symmetry and the atom positions. |
| Occupancy | The occupation of an atom site. |
| Atomic displacement parameters (ADPs) | Displacement around an atom's average position. Isotropic and anisotropic representations use different parameters. |
| Scale factor | The weight of a structure's contribution to an experiment's calculated intensity. Its scientific interpretation depends on the experiment model and phase conventions. |

## Files and dictionaries

| Term | Meaning |
| --- | --- |
| Edi (`.edi`) | EasyDiffraction's saved project format. It uses readable CIF-like syntax with keys that describe the project model. |
| CIF | Crystallographic Information File, a scientific exchange format with dictionaries maintained by the IUCr. A structural CIF and a complete Edi project serve different purposes. |
| coreCIF, pdCIF, magCIF | Dictionaries of general crystallographic, powder-diffraction and magnetic-structure quantities. Edi project keys are EasyDiffraction's project names, mapped to these where one applies. |
