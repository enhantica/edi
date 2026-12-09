<!-- The notes of the next release from dev (ADR-0072), one line per change under ## Added, ## Fixed or ## Changed. -->
<!-- Example line: - What the user can now do `desktop` `web` followed by the comment interfaces: desktop,web -->
<!-- Interfaces and tags: desktop, web, python (py), cli-python (cli-py), cli-standalone (cli). Emptied after each release. -->

## Added

- The magnetic symmetry dialog shows each magnetic group's irrep and its isotropy subgroups, can filter the groups by isotropy, and says why a level has no isotropy subgroup `desktop` `web` <!-- interfaces: desktop,web -->
- Mode-based structures: a structure with a parent record can be described by magnetic, displacive, occupancy and strain symmetry modes instead of atoms, chosen per mode type in the new Mode types table; each mode's amplitude is edited in its group or in the Parameters table, and the atoms follow `desktop` `web` <!-- interfaces: desktop,web -->
- Symmetry-mode amplitudes of a magnetic structure can be edited on the Main tab, and the moments follow `desktop` `web` <!-- interfaces: desktop,web -->
- Commensurate magnetic structures with several propagation vectors can be chosen in the magnetic symmetry dialog `desktop` `web` <!-- interfaces: desktop,web -->
- Magnetic symmetry analysis, propagation vector search and magnetic group selection from Python and from python -m edi `py` `cli-py` <!-- interfaces: python,cli-python -->
- The Ikeda-Carpenter time-of-flight peak profile, in the form of FullProf's profile 13. Its parameters are checked against their supported range and the data's time-of-flight range when a project opens, and a project outside it is refused with the reason. A silicon example from SEPD uses it `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Measured data from the online collection or a supported web address can be linked instead of copied: untick Copy data into the project when loading. The project keeps the data's address and checksum and downloads the data again when a fit needs it; offline, a linked project fits only from data already in the cache `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A single local measured-data file can be linked the same way, so the experiment reads the file where it is and the project keeps its location `desktop` `py` <!-- interfaces: desktop,python -->
- From web has a Web address row: a direct file address, a GitHub file or folder (pinned to its commit), or a folder with an edi index or a plain file listing. Structures, experiments and projects loaded this way are always copied `desktop` `web` <!-- interfaces: desktop,web -->
- A whole collection entry of several files can be linked as one scan `desktop` `web` <!-- interfaces: desktop,web -->
- Read powder patterns from NeXus files, including every time-of-flight bank, Q axes, the wavelength and bank calibration, and MAX IV DanMAX azimuthal integration files `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Fit a linked NeXus series point by point. When the host answers range requests and the file has a checked block table, only the blocks each point needs are read; otherwise the file is downloaded whole and checked first, and a new direct address without a table is downloaded once to make one `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Save and open a project as one NeXus (HDF5) file, in the desktop and web apps and from Python, with HRPT examples kept that way `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Loading measured data asks in one popup only what edi cannot read from the file, such as a wavelength or the X-ray tube lines, and offers Automatic excluded regions, Automatic background and Automatic scale as checkboxes `desktop` `web` <!-- interfaces: desktop,web -->
- The same essential values and detected regions are offered from Python `py` <!-- interfaces: python -->
- An Estimate button in the Excluded regions group finds the direct-beam region of constant-wavelength powder data and the noisy ends of time-of-flight data, added as one undoable edit `desktop` `web` <!-- interfaces: desktop,web -->
- Include test builds: a checkbox under the choices in the Maintenance Tool, and the same switch in Preferences, Updates, offers the newest test build as an ordinary update. It is off by default `desktop` <!-- interfaces: desktop -->
- Tutorials are now a learning path of short lessons in sections, from getting started to magnetic structures and several datasets. Each lesson runs in the app from Home, Tutorials, and has Python notebook and command-line versions in the documentation with matching steps `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The Interface tour is split into three shorter tours that follow the app's layout `desktop` `web` <!-- interfaces: desktop,web -->
- An Info tab in the sidebar collects the read-only results, such as bonds and values written by the program, and its table values can be copied `desktop` `web` <!-- interfaces: desktop,web -->
- A new icon set shared by the app, the documentation website and exported reports, with an Icon style choice of Solid, Light or Technical in Preferences; tabs show an icon beside their name, or the icon alone when narrow `desktop` `web` <!-- interfaces: desktop,web -->
- A simulated NiO pattern as a type IV magnetic example `desktop` `web` <!-- interfaces: desktop,web -->

## Changed

- Standard assistant fits follow the same steps whichever provider and model you use, ChatGPT, Claude or GitHub Copilot `desktop` <!-- interfaces: desktop -->
- Imported FullProf projects keep each powder phase's own peak widths, and a phase with fixed reflection intensities stays fixed, with its scale fitted instead `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Sharing phase ratios across a set of experiments moved to the Experiment page's Extra tab, as Share these phase ratios with the set `desktop` `web` <!-- interfaces: desktop,web -->
- The parameter popup is laid out like the sidebar's groups, and every tab orders crystal groups before magnetic ones `desktop` `web` <!-- interfaces: desktop,web -->
- Only the peak types of the experiment's beam mode are listed `desktop` `web` <!-- interfaces: desktop,web -->
- Tooltips, help and refusals use one tooltip style throughout the app `desktop` `web` <!-- interfaces: desktop,web -->
- Fit reports show magnetic intensities and the magnetic tick row, and a missing uncertainty as an em dash `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->

## Fixed

- Edits during a scan no longer refresh every dataset at once, and the pattern axes stay put when the shown dataset changes `desktop` `web` <!-- interfaces: desktop,web -->
- Appending a constraint keeps free parameters free `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Undo restores a batch edit together with the mode and selection it changed `desktop` `web` <!-- interfaces: desktop,web -->
- Opening a structure fills in missing Wyckoff letters `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Saved windows reopen on screen when they were left between displays `desktop` <!-- interfaces: desktop -->
- Updates keep newer installed components, and the Maintenance Tool starts only once `desktop` <!-- interfaces: desktop -->
- The assistant ends Connecting when the provider refuses to start, and refuses to save during a fit trial `desktop` <!-- interfaces: desktop -->
- New feedback drafts are kept when a submission completes `desktop` <!-- interfaces: desktop -->
- Wide tables show a sideways scroll bar, and the single-crystal reflections scroll sideways in the sidebar `desktop` `web` <!-- interfaces: desktop,web -->
