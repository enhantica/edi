## ➕ Added

- View magnetic groups’ irreps and isotropy subgroups, filter by isotropy and see why subgroups are unavailable. `desktop` `web` <!-- interfaces: desktop,web -->
- Choose commensurate magnetic structures with several propagation vectors in the magnetic symmetry dialog. `desktop` `web` <!-- interfaces: desktop,web -->
- Use Modes to switch families between atoms and parent-relative amplitudes in Parameters, with one-step undo. `desktop` `web` <!-- interfaces: desktop,web -->
- Search for propagation vectors, analyse magnetic symmetry and select magnetic groups. `py` `cli-py` <!-- interfaces: python,cli-python -->
- Use FullProf’s Ikeda-Carpenter time-of-flight profile 13, with range checks and a silicon example from SEPD. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Link measured data from the online collection or a web address for on-demand download and offline reuse. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Link one local measured-data file so the experiment reads it from its original location. `desktop` `py` <!-- interfaces: desktop,python -->
- From web address loads files and folders, including GitHub, and copies structures and experiments, while From online database searches collections. `desktop` `web` <!-- interfaces: desktop,web -->
- Link all files in an online collection entry as one scan. `desktop` `web` <!-- interfaces: desktop,web -->
- Import NeXus powder patterns, including multi-bank time-of-flight and calibrated Q or d series, and MAX IV DanMAX azimuthal integrations. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Fit NeXus series sequentially, loading only needed data where supported and limiting full web downloads to 50 MB. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- In the file chooser, load all NeXus (HDF5) patterns for a sequential fit or just the first. `desktop` <!-- interfaces: desktop -->
- Save and open single-file NeXus (HDF5) projects, including HRPT examples, and fit them from the command line. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Supply missing data details and choose automatic estimates for excluded regions, background and scale in one dialog. `desktop` `web` <!-- interfaces: desktop,web -->
- When loading measured data in Python, review required values and automatically detected regions. `py` <!-- interfaces: python -->
- Estimate excluded regions around the direct beam or at noisy time-of-flight ends, with one-step undo. `desktop` `web` <!-- interfaces: desktop,web -->
- Opt in to preview updates in Preferences or the Maintenance Tool. `desktop` <!-- interfaces: desktop -->
- View and copy read-only results such as bond values in the sidebar’s Info tab. `desktop` `web` <!-- interfaces: desktop,web -->
- Explore type IV magnetic symmetry with a simulated NiO pattern. `desktop` `web` <!-- interfaces: desktop,web -->
- Open and fit FullProf projects with symmetry-mode amplitudes, including the four-bank Ho2BaCuO5 example from WISH. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Open and start fitting linked scans while files download, with progress in the fit bar. `desktop` <!-- interfaces: desktop -->
- Model size and strain per powder phase using isotropic broadening, Stephens strain, crystallite shapes or Laue-class size. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Choose Combined or Separate Peak widths in the Peak profile row: Combined fits one set of widths for instrument and sample, Separate keeps the instrument’s widths from its file and fits each phase’s size and strain; older projects without size and strain open as Combined. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- See peak widths from size and strain for each reflection in the reflection table. `desktop` `web` <!-- interfaces: desktop,web -->
- Learn to fit crystallite size and strain with the LaMnO₃ lesson. `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Load FullProf, GSAS-II, GSAS, MAUD or CIF instrument resolution files with values fixed until freed. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Save a calibrated instrument in FullProf, GSAS-II or CIF format. `desktop` `py` <!-- interfaces: desktop,python -->
- Set, switch off or reset to automatic the bond lengths of each element pair in Bond settings. `desktop` `web` <!-- interfaces: desktop,web -->
- List and set element-pair bond lengths from Python and both command lines. `py` `cli-py` `cli` <!-- interfaces: python,cli-python,cli-standalone -->

## 🔄 Changed

- Magnetic patterns calculate faster by skipping reflections too weak to matter, with a limit you can set or read from a FullProf .pcr. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Follow short tutorials, most with Python and command-line versions, and use desktop for assistant lessons. `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Explore the interface in three shorter tours. `desktop` `web` <!-- interfaces: desktop,web -->
- New icons span the app, docs and reports, with compact icon-only tabs and Solid, Light or Technical styles. `desktop` `web` <!-- interfaces: desktop,web -->
- Scans and multi-bank series appear as one experiment, with banks shown in the dataset selector. `desktop` `web` <!-- interfaces: desktop,web -->
- Loading another instrument file updates only the settings it specifies. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Track fit stages, sequential fit time remaining and data loading with a Stop button in the status bar. `desktop` `web` <!-- interfaces: desktop,web -->
- Standard assistant fits follow the same steps in ChatGPT, Claude and GitHub Copilot. `desktop` <!-- interfaces: desktop -->
- Imported FullProf phases keep their peak widths and refine scale when reflection intensities are fixed. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Share the template experiment’s phase ratios under Experiment → Extra. `desktop` `web` <!-- interfaces: desktop,web -->
- The parameter pop-up matches the sidebar groups and lists crystal groups before magnetic groups. `desktop` `web` <!-- interfaces: desktop,web -->
- Choose from peak types that match the experiment’s beam mode. `desktop` `web` <!-- interfaces: desktop,web -->
- Tips, help and explanations use the same style throughout the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Fit reports show magnetic intensities and magnetic reflection ticks. `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Each multi-bank example uses one experiment and keeps each bank’s own calibration and background. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Parameters have new names: a sidebar field shows a word and a symbol (Length a, Gauss U, Size G), the Analysis table a short name without program codes (μR/λ for ABSCOR1, η₀ for Eta0), and a tooltip the full name; every text takes its colour and size from one set of text roles, darker and easier to read in both themes `desktop` `web` <!-- interfaces: desktop,web -->
- Polyhedra are drawn only around cations with 4 to 6 nearest anions, so a perovskite’s A site stays a sphere. `desktop` `web` <!-- interfaces: desktop,web -->
- Tolerance in Bond settings is now called Bond length margin. `desktop` `web` <!-- interfaces: desktop,web -->
- A staged fit frees U, V, W and one Lorentzian width, the non-zero one or else Y, then X or Z one at a time, the same in the Fit panel, Python and the assistant. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- The Ho₂BaNiO₅ D1B and Ho₂BaCuO₅ WISH examples start away from their fitted values, so a fit has something to do. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->

## 🐞 Fixed

- GSAS time-of-flight and constant-wavelength imports separate detector banks and correct intensities for bin width. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Editing a scan refreshes fewer datasets, and switching datasets keeps the pattern axes fixed. `desktop` `web` <!-- interfaces: desktop,web -->
- Adding a constraint keeps free parameters free. `desktop` `web` <!-- interfaces: desktop,web -->
- Standard fit results show an em dash when a parameter has no uncertainty. `desktop` `py` <!-- interfaces: desktop,python -->
- Undo a batch edit to restore the previous values, mode and selection. `desktop` `web` <!-- interfaces: desktop,web -->
- Opening a structure fills in missing Wyckoff letters. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Windows left between displays reopen on screen. `desktop` <!-- interfaces: desktop -->
- Updates keep newer installed components, and the Maintenance Tool opens only once. `desktop` <!-- interfaces: desktop -->
- The assistant clears Connecting when a provider fails to start and blocks saving during fit trials. `desktop` <!-- interfaces: desktop -->
- Sending feedback keeps any new draft you started during submission. `desktop` <!-- interfaces: desktop -->
- Scroll wide tables sideways, including single-crystal reflections in the sidebar. `desktop` `web` <!-- interfaces: desktop,web -->
- Sequential fits show calculated patterns, backgrounds, residuals and peak ticks for every bank at each fitted point. `desktop` `web` <!-- interfaces: desktop,web -->
- Switch structures on, off or solo with one recalculation and one-step undo. `desktop` `web` <!-- interfaces: desktop,web -->
