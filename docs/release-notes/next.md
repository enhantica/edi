<!-- The notes of the next release from dev (ADR-0072), one line per change under ## Added, ## Fixed or ## Changed. -->
<!-- Example line: - What the user can now do `desktop` `web` followed by the comment interfaces: desktop,web -->
<!-- Interfaces and tags: desktop, web, python (py), cli-python (cli-py), cli-standalone (cli). Emptied after each release. -->

## Added

- Magnetic irreps and symmetry modes: the magnetic symmetry dialog shows each group's irrep and isotropy subgroups, filters the groups by isotropy and says why a level has none `desktop` `web` <!-- interfaces: desktop,web -->
- Symmetry-mode amplitudes of a magnetic structure can be edited on the Main tab, and the moments follow `desktop` `web` <!-- interfaces: desktop,web -->
- ISODISTORT mode files open and save with their mode amplitudes `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Commensurate magnetic structures with several propagation vectors can be chosen in the magnetic symmetry dialog `desktop` `web` <!-- interfaces: desktop,web -->
- Magnetic symmetry analysis, propagation vector search and magnetic group selection from Python and the command line `py` `cli-py` `cli` <!-- interfaces: python,cli-python,cli-standalone -->
- The Ikeda-Carpenter time-of-flight peak profile, the same as FullProf's profile 13, with a silicon example from SEPD `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Link measured data from the online collection or any web address instead of copying it; the load popup offers Copy or Link, and a linked project fits against the same checked data again, also offline from the cache `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Load data from a typed web address in From web, and link a whole collection entry of several files as one scan `desktop` `web` <!-- interfaces: desktop,web -->
- Read powder patterns from NeXus files, including every time-of-flight bank, Q axes, the wavelength and bank calibration, and MAX IV DanMAX azimuthal integration files `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Fit a large NeXus series point by point, reading only the parts of the file each point needs, from disk or over the web `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Save and open a project as one NeXus (HDF5) file, in the desktop and web apps and from Python, with HRPT examples kept that way `desktop` `web` `py` `cli-py` <!-- interfaces: desktop,web,python,cli-python -->
- Loading measured data asks in one popup only what edi cannot read from the file, such as a wavelength or the X-ray tube lines, and offers automatic excluded regions, background and scale as checkboxes `desktop` `web` <!-- interfaces: desktop,web -->
- The same essential values and detected regions are offered from Python `py` <!-- interfaces: python -->
- An Estimate button in the Excluded regions group finds the direct-beam region of constant-wavelength data and the noisy ends of time-of-flight data, added as one undoable edit `desktop` `web` <!-- interfaces: desktop,web -->
- Include test builds: a checkbox next to Update in the Maintenance Tool, and the same switch in Settings, offers the newest test build as an ordinary update. It is off by default `desktop` <!-- interfaces: desktop -->
- Tutorials are now a learning path of short lessons in seven sections, each available in the app, as a Python notebook and for the command line with matching steps `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The Interface tour is split into three shorter tours that follow the app's layout `desktop` `web` <!-- interfaces: desktop,web -->
- Search the examples by sample and instrument `desktop` `web` <!-- interfaces: desktop,web -->
- An Info tab collects the read-only results, such as bonds and values written by the program, and its table values can be copied `desktop` `web` <!-- interfaces: desktop,web -->
- A new icon set: every tab, table, chart and report concept has its own icon, and narrow tabs show the icon alone `desktop` `web` <!-- interfaces: desktop,web -->
- A simulated NiO pattern as a type IV magnetic example `desktop` `web` <!-- interfaces: desktop,web -->

## Changed

- The AI assistant runs the standard fitting steps the same way whichever provider and model you use, so ChatGPT, Claude and GitHub Copilot reach similar fits `desktop` <!-- interfaces: desktop -->
- FullProf projects keep each powder phase's own peak widths, and phases with fixed reflection intensities import as such, fitting the scale instead `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The parameter popup is laid out like the sidebar's groups, and every tab orders crystal groups before magnetic ones `desktop` `web` <!-- interfaces: desktop,web -->
- Only the peak types of the experiment's beam mode are listed `desktop` `web` <!-- interfaces: desktop,web -->
- Tooltips, help and refusals use one tooltip style throughout the app `desktop` `web` <!-- interfaces: desktop,web -->
- Fit reports show magnetic intensities and the magnetic tick row, and a missing uncertainty as an em dash `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->

## Fixed

- Scan views and charts stay responsive while a fit or an edit publishes its results, and the pattern axes no longer jump when the dataset changes `desktop` `web` <!-- interfaces: desktop,web -->
- Appending a constraint keeps free parameters free `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Undo restores a batch edit together with the mode and selection it changed `desktop` `web` <!-- interfaces: desktop,web -->
- Opening a structure fills in missing Wyckoff letters `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Saved windows reopen on screen when they were left between displays `desktop` <!-- interfaces: desktop -->
- Updates keep newer installed components, and the Maintenance Tool starts only once `desktop` <!-- interfaces: desktop -->
- The assistant ends Connecting when the provider refuses to start, and refuses to save during a fit trial `desktop` <!-- interfaces: desktop -->
- New feedback drafts are kept when a submission completes `desktop` <!-- interfaces: desktop -->
- Wide tables show a sideways scroll bar, and the single-crystal reflections scroll sideways in the sidebar `desktop` `web` <!-- interfaces: desktop,web -->
