<!-- The notes of the next release from dev (ADR-0072), one line per change under ## Added, ## Fixed or ## Changed. -->
<!-- Example line: - What the user can now do `desktop` `web` followed by the comment interfaces: desktop,web -->
<!-- Interfaces and tags: desktop, web, python (py), cli-python (cli-py), cli-standalone (cli). Emptied after each release. -->

## Added

- The magnetic symmetry dialog shows each magnetic group's irrep and its isotropy subgroups, can filter the groups by isotropy, and says why a level has no isotropy subgroup `desktop` `web` <!-- interfaces: desktop,web -->
- Commensurate magnetic structures with several propagation vectors can be chosen in the magnetic symmetry dialog `desktop` `web` <!-- interfaces: desktop,web -->
- The Modes cell of the Structures table opens Symmetry modes, where each mode family can be switched between atom-based and mode-based in one step to undo: switching one on decomposes the structure from its parent into that family's modes, and the mode amplitudes appear in the Parameters table `desktop` `web` <!-- interfaces: desktop,web -->
- Magnetic symmetry analysis, propagation vector search and magnetic group selection from Python and from python -m edi `py` `cli-py` <!-- interfaces: python,cli-python -->
- The Ikeda-Carpenter time-of-flight peak profile, in the form of FullProf's profile 13. Its parameters are checked against their supported range and the data's time-of-flight range when a project opens, and a project outside it is refused with the reason. A silicon example from SEPD uses it `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Measured data from the online collection or a supported web address can be linked instead of copied: in the app, untick Copy data into the project when loading it. The project keeps the data's address and checksum, and the app, Python, python -m edi and the standalone edi fit download the data again when a fit of a linked project needs it; offline, only data already in the cache can be fitted `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A single local measured-data file can be linked the same way, so the experiment reads the file where it is and the project keeps its location `desktop` `py` <!-- interfaces: desktop,python -->
- From web address loads what an address names: a file, a GitHub file or folder (pinned to its commit), or a folder with a plain file listing. The search of COD and the EasyDiffraction collection is now From online database. Structures and experiments loaded from an address are always copied `desktop` `web` <!-- interfaces: desktop,web -->
- A whole collection entry of several files can be linked as one scan `desktop` `web` <!-- interfaces: desktop,web -->
- Read powder patterns from NeXus files, including Q axes, the wavelength and bank calibration (a series in Q or d needs them in its file), and MAX IV DanMAX azimuthal integration files. A time-of-flight file of several banks loads as one experiment per bank in the app, or with ExperimentFactory.banks_from_data_path in Python; python -m edi and the standalone edi fit a project prepared that way `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Fit a NeXus series point by point. A local file is read in place, only the rows shown or fitted. A series linked from the collection or a web address is checked against its saved checksum: where the host answers range requests and the file has a checked block table, only the blocks a fit needs are downloaded; otherwise the desktop app, Python and both command lines download the file whole once, and the web app refuses a file over 50 MB `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- From file asks, for a NeXus file holding a series, whether to load all its patterns for a sequential fit or the first only, and the menu lists the NeXus and HDF5 file types `desktop` <!-- interfaces: desktop -->
- Save and open a project as one NeXus (HDF5) file, in the desktop and web apps and from Python, with HRPT examples kept that way; python -m edi and the standalone edi fit such a file `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Loading measured data asks in one popup only what edi cannot read from the file, such as a wavelength or the X-ray tube lines, and offers Automatic excluded regions, Automatic background and Automatic scale as checkboxes `desktop` `web` <!-- interfaces: desktop,web -->
- The same essential values and detected regions are offered from Python `py` <!-- interfaces: python -->
- An Estimate button in the Excluded regions group finds the direct-beam region of constant-wavelength powder data and the noisy ends of time-of-flight data, added as one undoable edit `desktop` `web` <!-- interfaces: desktop,web -->
- Include test builds: a checkbox under the choices in the Maintenance Tool, and the same switch in Preferences, Updates, offers the newest test build as an ordinary update. It is off by default `desktop` <!-- interfaces: desktop -->
- Tutorials are now a learning path of short lessons in seven sections, from getting started to the AI assistant. Each lesson runs in the app from Home, Tutorials, and most also have Python notebook and python -m edi versions in the documentation with matching steps; the two assistant lessons are for the desktop app only `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- The Interface tour is split into three shorter tours that follow the app's layout `desktop` `web` <!-- interfaces: desktop,web -->
- An Info tab in the sidebar collects the read-only results, such as bonds and values written by the program, and its table values can be copied `desktop` `web` <!-- interfaces: desktop,web -->
- A new icon set shared by the app, the documentation website and exported reports, with an Icon style choice of Solid, Light or Technical in Preferences; tabs show an icon beside their name, or the icon alone when narrow `desktop` `web` <!-- interfaces: desktop,web -->
- A simulated NiO pattern as a type IV magnetic example `desktop` `web` <!-- interfaces: desktop,web -->
- FullProf projects that describe structures by symmetry-mode amplitudes open and fit, with FullProf's four-bank Ho2BaCuO5 example from WISH among the examples `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- An experiment holds its datasets: a scan or a series of several banks is one experiment in the Experiments table, the status bar and the dataset selector, which shows each dataset's banks `desktop` `web` <!-- interfaces: desktop,web -->
- A linked scan opens at once and downloads its files as you look at them and as the fit reaches them, with the download shown in the fit bar; Fit can start before every file is here `desktop` <!-- interfaces: desktop -->
- Each phase of a powder experiment has its own size and strain model: isotropic, Stephens strain, a crystallite shape with lengths in nm, or a Laue-class size. FullProf projects with these models open with them `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The reflection table can show the size and strain width of each reflection `desktop` `web` <!-- interfaces: desktop,web -->
- The Crystallite size and strain lesson fits both on LaMnO₃ `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Load an instrument resolution file (FullProf .irf, GSAS-II .instprm, GSAS .prm, MAUD .par or CIF) for an experiment, with its values fixed until you free them, so a fit refines only the sample `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Save a calibrated instrument as a FullProf, GSAS-II or CIF instrument file `desktop` `py` <!-- interfaces: desktop,python -->
- Load an instrument file over an experiment that already has an instrument: what the file states replaces it, and what it does not state stays `desktop` `web` `py` <!-- interfaces: desktop,web,python -->

## Changed

- The status bar shows a fit's main steps instead of flickering between inner ones, a steady countdown of a sequential fit's time left, and a data load's progress with Stop where a fit shows its own `desktop` `web` <!-- interfaces: desktop,web -->
- Standard assistant fits follow the same steps whichever provider and model you use, ChatGPT, Claude or GitHub Copilot `desktop` <!-- interfaces: desktop -->
- Imported FullProf projects keep each powder phase's own peak widths, and a phase with fixed reflection intensities stays fixed, with its scale fitted instead; python -m edi and the standalone edi fit such projects the same way `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Share phase ratios, which makes the experiments of a set use the template experiment's phase ratios, moved to the Experiment page's Extra tab `desktop` `web` <!-- interfaces: desktop,web -->
- The parameter popup is laid out like the sidebar's groups, and every tab orders crystal groups before magnetic ones `desktop` `web` <!-- interfaces: desktop,web -->
- Only the peak types of the experiment's beam mode are listed `desktop` `web` <!-- interfaces: desktop,web -->
- Tooltips, help and refusals use one tooltip style throughout the app `desktop` `web` <!-- interfaces: desktop,web -->
- Fit reports show magnetic intensities and the magnetic tick row, also from python -m edi report `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Multi-bank examples now group detector banks under one experiment, with each bank keeping its own calibration and background. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Bruker `.raw` (versions 1 to 4) and `.brml` files load as measured data, one dataset per range, with the tube's wavelengths, and are copied into the project `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- PANalytical `.xrdml`, Rigaku `.ras` and `.rasx`, STOE `.raw` and ILL `.dat` files (FullProf's D1B/D20, D1A/D2B and two-axis layouts) load as measured data the same way `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- GSAS projects (`.EXP`), MAUD X-ray analyses (`.par`) and TOPAS input files (`.inp`) open as edi projects, with their phases, histograms, data files, profiles, backgrounds and refinement flags; what edi cannot hold is named and the import stops `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->

## Fixed

- A GSAS data file (one with a BANK record) loads as measured data, time of flight or constant wavelength, with one dataset per detector bank. It was read as plain columns, with the intensities still multiplied by the bin width and several banks mixed into one pattern `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Edits during a scan no longer refresh every dataset at once, and the pattern axes stay put when the shown dataset changes `desktop` `web` <!-- interfaces: desktop,web -->
- Appending a constraint keeps free parameters free `desktop` `web` <!-- interfaces: desktop,web -->
- The standard fit sequence's result table shows an em dash for a parameter without an uncertainty `desktop` `py` <!-- interfaces: desktop,python -->
- Undo restores a batch edit together with the mode and selection it changed `desktop` `web` <!-- interfaces: desktop,web -->
- Opening a structure fills in missing Wyckoff letters `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Saved windows reopen on screen when they were left between displays `desktop` <!-- interfaces: desktop -->
- Updates keep newer installed components, and the Maintenance Tool starts only once `desktop` <!-- interfaces: desktop -->
- The assistant ends Connecting when the provider refuses to start, and refuses to save during a fit trial `desktop` <!-- interfaces: desktop -->
- New feedback drafts are kept when a submission completes `desktop` <!-- interfaces: desktop -->
- Wide tables show a sideways scroll bar, and the single-crystal reflections scroll sideways in the sidebar `desktop` `web` <!-- interfaces: desktop,web -->
- During a sequential fit every bank of a fitted point shows its calculated pattern, background, residual and peak ticks, not only the bank selected when the fit started `desktop` `web` <!-- interfaces: desktop,web -->
- Choosing one structure of many with the solo button or switching one on or off is one step to undo and recalculates once `desktop` `web` <!-- interfaces: desktop,web -->
