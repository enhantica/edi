## ➕ Added

- Undo and redo edits and the first data load; replaced or removed data cannot be brought back. `desktop` `web` <!-- interfaces: desktop,web -->
- Open GSAS, MAUD, TOPAS, Jana2006 and Jana2020 projects. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Load Bruker, PANalytical, Rigaku, STOE and older ILL data, with their wavelengths where given. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Export TOPAS, MAUD, Jana2020 and GSAS-II projects. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Fit X-ray surface roughness with the Suortti or Pitschke model. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Use isotopes such as ¹¹B and ⁷Li in neutron fits. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Pick atoms in a periodic table with isotope abundances and neutron scattering data. `desktop` `web` <!-- interfaces: desktop,web -->
- Recover an unsaved project after the app closes unexpectedly. `desktop` <!-- interfaces: desktop -->
- Show steps explains what Auto fit tried, kept or took back. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- With Show actions on, watch Auto fit work and set the values it holds in their fields. `desktop` <!-- interfaces: desktop -->
- Save measured and fitted patterns as CSV, or the shown structure as CIF. `desktop` `web` <!-- interfaces: desktop,web -->

## 🔄 Changed

- Auto fit adjusts the profile, then the structure, then both, and explains which values it holds. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Choose Fast descent, Ladder or Combined for fits. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Le Bail updates the intensities at each fit step, so results can differ from 26.20. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Editing a fitted value clears its uncertainty and marks the result as changed. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Folded sidebar groups show as icons and leave room for the open group's table. `desktop` `web` <!-- interfaces: desktop,web -->
- Choose how data files become experiments, and enter a missing wavelength or time-of-flight calibration. `desktop` `web` <!-- interfaces: desktop,web -->
- Instrument files now end in .edi, and older .cif files still load. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Constraints and Excluded regions apply when you leave a complete row, and an invalid row explains why. `desktop` `web` <!-- interfaces: desktop,web -->
- 26.20 cannot open projects with surface roughness or continue scans saved by this version. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Data with missing or all equal uncertainties get counting errors instead. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- For natural Sm, Eu, Gd and Cd, only the real part of the neutron scattering length is used. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: Auto fit can be slow with several large datasets; turn off Show actions to speed it up. `desktop` <!-- interfaces: desktop -->
- Known limit: with Show actions on, Auto fit can use Free boxes, constraints or a new background it does not show. `desktop` <!-- interfaces: desktop -->
- Known limit: Save project as needs a new name, even after Replace; use Save to update the open project. `desktop` <!-- interfaces: desktop -->
- Known limit: a project made from an example without authors is saved with '.' as its author. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: the first save of a report with PDF can be refused just after its page opens; save it again. `desktop` `web` <!-- interfaces: desktop,web -->
- Known limit: reports saved with a Q or sin θ/λ axis may be called out of date. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: Stacked can stay empty in a narrow, low window; make the window larger. `desktop` `web` <!-- interfaces: desktop,web -->
- Known limit: on a Mac, text typed to the assistant and not sent is lost when edi quits. `desktop` <!-- interfaces: desktop -->
- Known limit: on a Mac, a project closed with Reset may open again at the next start. `desktop` <!-- interfaces: desktop -->

## 🐞 Fixed

- ZIP and HDF5 archives saved with Keep linked open again. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Opening a project while another loads or during a lesson no longer closes the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Saved fits keep their patterns and the uncertainties of tied values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Pawley fits and time-of-flight calculations are faster. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Stop keeps the earlier values and results when you fit one of several experiments. `desktop` `web` <!-- interfaces: desktop,web -->
- Show actions runs faster on large tables and gets past filters and slow menus. `desktop` <!-- interfaces: desktop -->
- Projects open after edits that remove fitted parameters. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Narrow tables show fewer digits, so values and uncertainties fit. `desktop` `web` <!-- interfaces: desktop,web -->
- Tables of atoms keep their first columns in view when you scroll sideways. `desktop` `web` <!-- interfaces: desktop,web -->
- Aliases opens and scrolls faster in large projects. `desktop` `web` <!-- interfaces: desktop,web -->
- FullProf imports use shorter constraints. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- On a Mac, Save project as with Copy works for linked series with accents in their names. `desktop` <!-- interfaces: desktop -->
- Scan fits start faster and skip unreadable files. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Save protects changes made outside the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Fit results flag undetermined and unphysical values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The first switch from Project to Structure is smooth. `desktop` `web` <!-- interfaces: desktop,web -->
- The frame of a tutorial step surrounds the whole view it is about and no longer covers what it points at. `desktop` `web` <!-- interfaces: desktop,web -->
- The window opens at its last size, maximized if you closed it so, and its content fills it at once on a Mac. `desktop` <!-- interfaces: desktop -->
- The main view keeps showing the selected tab after a resize. `desktop` `web` <!-- interfaces: desktop,web -->
- On Windows, the app closes cleanly and keeps unsent assistant text; a last message about the earlier session can appear. `desktop` <!-- interfaces: desktop -->
- The update window lists only what is new in this app and draws file names and indices properly. `desktop` <!-- interfaces: desktop -->
