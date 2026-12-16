---
icon: fa5/bullhorn
---

# What's new

Changes in published EasyDiffraction releases, newest first. The labels show which part of EasyDiffraction a change affects:

- **:fa5-desktop: desktop**{ .ed-release-interface } Affects the EasyDiffraction desktop app
- **:fa5-globe: web**{ .ed-release-interface } Affects the EasyDiffraction web app
- **:simple-python: py**{ .ed-release-interface } Affects the Python API in scripts or notebooks
- **:simple-python: cli-py**{ .ed-release-interface } Affects the CLI installed from the Python package
- **:fa5-terminal: cli**{ .ed-release-interface } Affects the standalone CLI executable

## [v26.19 · 15 Dec 2026](https://github.com/enhantica/edi/releases/tag/v26.19)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**

- View magnetic groups’ irreps and isotropy subgroups, filter by isotropy and see why subgroups are unavailable. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Choose commensurate magnetic structures with several propagation vectors in the magnetic symmetry dialog. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Use Modes to switch families between atoms and parent-relative amplitudes in Parameters, with one-step undo. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Search for propagation vectors, analyse magnetic symmetry and select magnetic groups. **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }
- Use FullProf’s Ikeda-Carpenter time-of-flight profile 13, with range checks and a silicon example from SEPD. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Link measured data from the online collection or a web address for on-demand download and offline reuse. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Link one local measured-data file so the experiment reads it from its original location. **:fa5-desktop: desktop**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }
- Load files and folders from a web address, including GitHub, or search collections in the online database. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Link all files in an online collection entry as one scan. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Import NeXus powder patterns, including multi-bank time-of-flight, Q or d series and DanMAX integrations. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Fit NeXus series sequentially, loading only needed data where supported and limiting full web downloads to 50 MB. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- In the file chooser, load all NeXus (HDF5) patterns for a sequential fit or just the first. **:fa5-desktop: desktop**{ .ed-release-interface }
- Save and open single-file NeXus (HDF5) projects, including HRPT examples, and fit them from the command line. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Supply missing data details and choose automatic estimates for excluded regions, background and scale in one dialog. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- When loading measured data in Python, review required values and automatically detected regions. **:simple-python: py**{ .ed-release-interface }
- Estimate excluded regions around the direct beam or at noisy time-of-flight ends, with one-step undo. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Opt in to preview updates in Preferences or the Maintenance Tool. **:fa5-desktop: desktop**{ .ed-release-interface }
- View and copy read-only results such as bond values in the sidebar’s Info tab. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Explore type IV magnetic symmetry with a simulated NiO pattern. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Open and fit FullProf projects with symmetry-mode amplitudes, including the four-bank Ho2BaCuO5 example from WISH. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Open and start fitting linked scans while files download, with progress in the fit bar. **:fa5-desktop: desktop**{ .ed-release-interface }
- Model crystallite size and strain for each powder phase, including non-spherical grains. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Fit instrument and sample peak widths together or separately with the Peak widths choice. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- See peak widths from size and strain for each reflection in the reflection table. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Learn to fit crystallite size and strain with the LaMnO₃ lesson. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }
- Load FullProf, GSAS-II, GSAS, MAUD or CIF instrument resolution files with values fixed until freed. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Save a calibrated instrument in FullProf, GSAS-II or CIF format. **:fa5-desktop: desktop**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }
- Set, switch off or reset to automatic the bond lengths of each element pair in Bond settings. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- List and set element-pair bond lengths from Python and both command lines. **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**

- Magnetic patterns calculate faster by skipping very weak reflections, with a limit you can set. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Follow short tutorials, most with Python and command-line versions, and use desktop for assistant lessons. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }
- Explore the interface in three shorter tours. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- New icons span the app, docs and reports, with compact icon-only tabs and Solid, Light or Technical styles. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Scans and multi-bank series appear as one experiment, with banks shown in the dataset selector. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Loading another instrument file updates only the settings it specifies. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }
- Track fit stages, sequential fit time remaining and data loading with a Stop button in the status bar. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Standard assistant fits follow the same steps in ChatGPT, Claude and GitHub Copilot. **:fa5-desktop: desktop**{ .ed-release-interface }
- Imported FullProf phases keep their peak widths and fit the scale when reflection intensities are fixed. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Share the template experiment’s phase ratios under Experiment → Extra. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- The parameter pop-up matches the sidebar groups and lists crystal groups before magnetic groups. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Choose from peak types that match the experiment’s beam mode. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Tips, help and explanations use the same style throughout the app. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Fit reports show magnetic intensities and magnetic reflection ticks. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }
- Each multi-bank example uses one experiment and keeps each bank’s own calibration and background. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Parameters have clearer names with symbols, and text is darker and easier to read. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Polyhedra are drawn only around cations with 4 to 6 nearest anions, so a perovskite’s A site stays a sphere. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Tolerance in Bond settings is now called Bond length margin. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- The Ho₂BaNiO₅ D1B and Ho₂BaCuO₅ WISH examples start away from their fitted values, so a fit has something to do. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**

- GSAS time-of-flight and constant-wavelength imports separate detector banks and correct intensities for bin width. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Editing a scan refreshes fewer datasets, and switching datasets keeps the pattern axes fixed. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Adding a constraint keeps free parameters free. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Standard fit results show an em dash when a parameter has no uncertainty. **:fa5-desktop: desktop**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }
- Undo a batch edit to restore the previous values, mode and selection. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Opening a structure fills in missing Wyckoff letters. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Windows left between displays reopen on screen. **:fa5-desktop: desktop**{ .ed-release-interface }
- Updates keep newer installed components, and the Maintenance Tool opens only once. **:fa5-desktop: desktop**{ .ed-release-interface }
- The assistant clears Connecting when a provider fails to start and blocks saving during fit trials. **:fa5-desktop: desktop**{ .ed-release-interface }
- Sending feedback keeps any new draft you started during submission. **:fa5-desktop: desktop**{ .ed-release-interface }
- Scroll wide tables sideways, including single-crystal reflections in the sidebar. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Sequential fits show calculated patterns, backgrounds, residuals and peak ticks for every bank at each fitted point. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Switch structures on, off or solo with one recalculation and one-step undo. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-12-15 -->

---

## [v26.18.1 · 3 Dec 2026 preview](https://github.com/enhantica/edi/releases/tag/v26.18.1)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- Fit projects with the standalone command-line tool on macOS, Windows and Linux. **:fa5-terminal: cli**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- The installer shows a sharp, transparent logo and aligns the folder field with Browse. **:fa5-desktop: desktop**{ .ed-release-interface }
- The macOS Dock icon stays the same when EasyDiffraction opens. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-12-03 -->

---

## [v26.18.2 · 12 Dec 2026 preview](https://github.com/enhantica/edi/releases/tag/v26.18.2)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- View magnetic groups’ irreps and isotropy subgroups, filter by isotropy and see why subgroups are unavailable. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Choose commensurate magnetic structures with several propagation vectors in the magnetic symmetry dialog. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Use Modes to switch families between atoms and parent-relative amplitudes in Parameters, with one-step undo. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Search for propagation vectors, analyse magnetic symmetry and select magnetic groups. **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }
- Use FullProf’s Ikeda-Carpenter time-of-flight profile 13, with range checks and a silicon example from SEPD. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Link measured data from the online collection or a web address for on-demand download and offline reuse. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Link one local measured-data file so the experiment reads it from its original location. **:fa5-desktop: desktop**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }
- Load files or folders from web addresses, including GitHub, with projects, structures and experiments copied. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Link all files in an online collection entry as one scan. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Import NeXus powder patterns, including Q axes, time-of-flight banks and DanMAX integrations. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Fit NeXus series sequentially, loading only needed data where supported and limiting full web downloads to 50 MB. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Save and open single-file NeXus (HDF5) projects, including HRPT examples, and fit them from the command line. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Supply missing data details and choose automatic estimates for excluded regions, background and scale in one dialog. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- When loading measured data in Python, review required values and automatically detected regions. **:simple-python: py**{ .ed-release-interface }
- Estimate excluded regions around the direct beam or at noisy time-of-flight ends, with one-step undo. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Opt in to preview updates in Preferences or the Maintenance Tool. **:fa5-desktop: desktop**{ .ed-release-interface }
- View and copy read-only results such as bond values in the sidebar’s Info tab. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Explore type IV magnetic symmetry with a simulated NiO pattern. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Open and fit FullProf projects with symmetry-mode amplitudes, including the four-bank Ho2BaCuO5 example from WISH. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- Follow short tutorials, most with Python and command-line versions, and use desktop for assistant lessons. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }
- Explore the interface in three shorter tours. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- New icons span the app, docs and reports, with compact icon-only tabs and Solid, Light or Technical styles. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Standard assistant fits follow the same steps in ChatGPT, Claude and GitHub Copilot. **:fa5-desktop: desktop**{ .ed-release-interface }
- Imported FullProf phases keep their peak widths and fit the scale when reflection intensities are fixed. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Share the template experiment’s phase ratios under Experiment → Extra. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- The parameter pop-up matches the sidebar groups and lists crystal groups before magnetic groups. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Choose from peak types that match the experiment’s beam mode. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Tips, help and explanations use the same style throughout the app. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Fit reports show magnetic intensities and magnetic reflection ticks. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Editing a scan refreshes fewer datasets, and switching datasets keeps the pattern axes fixed. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Adding a constraint keeps free parameters free. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Standard fit results show an em dash when a parameter has no uncertainty. **:fa5-desktop: desktop**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }
- Undo a batch edit to restore the previous values, mode and selection. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Opening a structure fills in missing Wyckoff letters. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Windows left between displays reopen on screen. **:fa5-desktop: desktop**{ .ed-release-interface }
- Updates keep newer installed components, and the Maintenance Tool opens only once. **:fa5-desktop: desktop**{ .ed-release-interface }
- The assistant clears Connecting when a provider fails to start and blocks saving during fit trials. **:fa5-desktop: desktop**{ .ed-release-interface }
- Sending feedback keeps any new draft you started during submission. **:fa5-desktop: desktop**{ .ed-release-interface }
- Scroll wide tables sideways, including single-crystal reflections in the sidebar. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-12-12 -->

---

## [v26.18 · 1 Dec 2026](https://github.com/enhantica/edi/releases/tag/v26.18)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- Install any combination of ChatGPT, Claude and GitHub Copilot (including Enterprise Cloud) and sign in with your plan. **:fa5-desktop: desktop**{ .ed-release-interface }
- Switch between assistant accounts under Connect, with separate conversations for each account. **:fa5-desktop: desktop**{ .ed-release-interface }
- Enable on-device voice input in the installer or Maintenance Tool, then dictate and edit assistant messages. **:fa5-desktop: desktop**{ .ed-release-interface }
- Use type IV magnetic space groups with anti-translations, BNS Wyckoff letters and symmetry ties. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Find magnetic space groups for a propagation vector and add your choices as magnetic structures. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Mark unexplained peaks and use Find k to rank the k-vectors that index them. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Switch between Rietveld, Le Bail and Pawley fits while retaining the Rietveld structure. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- View and save extracted intensities, and find Pawley intensities in one Parameters row. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Import FullProf profile-matching phases as Le Bail and export Le Bail structures, including magnetic ones. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Fit all patterns in a scan together in one joint fit. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Share one parameter value across patterns in a scan or experiments in a joint fit. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Attach the AI assistant’s work report when sending feedback. **:fa5-desktop: desktop**{ .ed-release-interface }
- The logo wears a hat in December, and snow falls on Home. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- After upgrading to 26.18, future updates download only the parts that changed. **:fa5-desktop: desktop**{ .ed-release-interface }
- Keep using the app while measured data loads, with progress and a Cancel button. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Choose how many cores fitting uses in Preferences, with all cores used by default. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- The joint-fit column is now Shared, and Evolution calls its former Shared option Common. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- The web app asks you to close its first tab before using it in another. **:fa5-globe: web**{ .ed-release-interface }
- Use desktop for data files over 50 MB, which the web app rejects without closing its tab. **:fa5-globe: web**{ .ed-release-interface }
- Built-in tutorials open with a short introduction. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Refitting a scan starts each pattern from its latest result and preserves the template. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Open and save Windows paths containing accented letters or characters from other scripts. **:fa5-desktop: desktop**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Drag, snap and maximise the Windows app from its app bar. **:fa5-desktop: desktop**{ .ed-release-interface }
- COD CIF imports read setting suffixes, unquoted values and deuterium, and explain why magnetic symbols are rejected. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- The assistant restores your last conversation after a failed start. **:fa5-desktop: desktop**{ .ed-release-interface }
- Undoing a fit restores its result in the status bar. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-12-01 -->

---

## [v26.17 · 27 Nov 2026](https://github.com/enhantica/edi/releases/tag/v26.17)

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Fixes missed web clicks and improves the assistant, Scan, Analysis and installing, with shorter version numbers. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Switching an experiment to time-of-flight no longer closes the app. **:fa5-desktop: desktop**{ .ed-release-interface }
- The Maintenance Tool shows information for the current release. **:fa5-desktop: desktop**{ .ed-release-interface }
- Update directly from installed 2026.11 versions to 26.17. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-27 -->

---

## [v2026.11.31 · 25 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.31)

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Typing a value replaces the old one. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-11-25 -->

---

## [v2026.11.30 · 25 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.30)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- Load and save projects from other programs. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }
- Use a shorter installer, work with larger cells and see R-factors for each fitted point. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- The app responds faster, fits the window and runs tutorials correctly. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Read magnetic structures, form factors and CIF files correctly. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-11-25 -->

---

## [v2026.11.29 · 19 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.29)

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Linked structure edits recalculate once, and the documentation has been updated. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-19 -->

---

## [v2026.11.28 · 19 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.28)

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Hovering over charts no longer closes the app, and fit results display without repeatedly resizing. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-19 -->

---

## [v2026.11.27 · 19 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.27)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- Use signed installers, work with magnetic structures and start projects without naming them first. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Ask the assistant to load data through the Experiments group. **:fa5-desktop: desktop**{ .ed-release-interface }
- The assistant can search for aliases by their full names. **:fa5-desktop: desktop**{ .ed-release-interface }
- Open older magnetic projects again. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-19 -->

---

## [v2026.11.24 · 18 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.24)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- Use signed installers and fit a series of patterns. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- See the contributors on the About page. **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-11-18 -->

---

## [v2026.11.22 · 17 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.22)

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- Installers and command-line tools are digitally signed on macOS and Windows. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- The macOS Maintenance Tool is digitally signed. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-17 -->

---

## [v2026.11.20 · 16 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.20)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- Fits run faster, and you can choose a stopping rule. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }
- Try Auto fits, take the survey and see the new opening animation and combined title bar. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

<!-- edi release date 2026-11-16 -->

---

## [v2026.11.14 · 13 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.14)

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- Scans respond faster and show clearer fit progress. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-13 -->

---

## [v2026.11.13 · 12 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.13)

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- The documentation shows updated tutorial screenshots. **:fa5-desktop: desktop**{ .ed-release-interface }
- Start the Windows installer from Command Prompt if Run anyway is missing. **:fa5-desktop: desktop**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- The assistant works on Windows, and installing EasyDiffraction adds shortcuts to open it. **:fa5-desktop: desktop**{ .ed-release-interface }

<!-- edi release date 2026-11-12 -->

---

## [v2026.11.12 · 12 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.12)

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- Follow tutorials in fewer steps and see numbers displayed consistently. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**
- The web app displays its release version. **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-11-12 -->

---

## [v2026.11.11 · 11 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.11)

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- Small improvements behind the scenes.

<!-- edi release date 2026-11-11 -->

---

## [v2026.11.10 · 11 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.10)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- See a survey notice, download buttons and an error message if the assistant cannot start. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface }

<!-- edi release date 2026-11-11 -->

---

## [v2026.11.9 · 11 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.9)

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- See updated documentation screenshots, follow corrected tutorials and cite EasyDiffraction using its DOI. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface }

<!-- edi release date 2026-11-11 -->

---

## [v2026.11.8 · 11 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.8)

**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**
- Small improvements behind the scenes.

<!-- edi release date 2026-11-11 -->

---

## [v2026.11.0 · 10 Nov 2026](https://github.com/enhantica/edi/releases/tag/v2026.11.0)

**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**
- The new EasyDiffraction is available. **:fa5-desktop: desktop**{ .ed-release-interface } **:fa5-globe: web**{ .ed-release-interface } **:simple-python: py**{ .ed-release-interface } **:simple-python: cli-py**{ .ed-release-interface } **:fa5-terminal: cli**{ .ed-release-interface }

<!-- edi release date 2026-11-10 -->
