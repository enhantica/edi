## ➕ Added

- Undo and redo edits and the first data load, but not replaced or removed data, Reset or a scan fitted again. `desktop` `web` <!-- interfaces: desktop,web -->
- Open GSAS, MAUD, TOPAS, Jana2006 and Jana2020 projects. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Load Bruker, PANalytical, Rigaku, STOE and older ILL data, with their wavelengths where given. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Export supported powder projects to TOPAS, MAUD, GSAS-II and Jana2020; the Jana2020 files are not yet tried in Jana2020. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Fit X-ray surface roughness with the Suortti or Pitschke model. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Use isotopes such as ¹¹B and ⁷Li in neutron fits. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Pick atoms in a periodic table with isotope abundances and neutron scattering data. `desktop` `web` <!-- interfaces: desktop,web -->
- Recover an unsaved project after the app closes unexpectedly. `desktop` <!-- interfaces: desktop -->
- Show steps explains what Auto fit tried, kept or took back. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- With Show actions on, watch Auto fit work and set the values it holds in their fields. `desktop` <!-- interfaces: desktop -->
- Save measured and fitted patterns as CSV, or the shown structure as CIF. `desktop` `web` <!-- interfaces: desktop,web -->

## 🔄 Changed

- With no Free box ticked, Auto fit adjusts the profile and, with a structure, then the structure and both; a single crystal has no profile step. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Auto fit tries to hold fitted values that cannot be true, such as a negative B, at their limit; Not physical marks the rest. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Combined replaces Auto and Fast descent and ladder; scans that used Fast descent and ladder can end at other values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Le Bail updates the intensities at each fit step, so it can end at other values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Editing a fitted value clears its uncertainty and marks the result as changed. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Choose how data files become experiments, and enter a missing wavelength or time-of-flight calibration. `desktop` `web` <!-- interfaces: desktop,web -->
- Instrument files now end in .edi, and older .cif files still load. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Constraints and Excluded regions apply when you leave a complete row, and an invalid row explains why. `desktop` `web` <!-- interfaces: desktop,web -->
- 26.20 cannot open projects saved with Combined or surface roughness, use most isotopes, or continue scans with start columns in results.csv. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Powder data without usable uncertainties get counting errors when you load them. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Powder points with a detector mask value, or a zero uncertainty beside usable ones, are left out of the fit. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A plain Eu with a moment is Eu²⁺, no longer Eu³⁺, unless an ion or form factor is given, so its magnetic pattern changes. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Patterns change where misprinted X-ray values of Ta, I, Ca, U, Bi⁵⁺ and Ru⁴⁺ are corrected. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Rounded coordinates you enter, such as 0.33 0.67, can be moved onto the special position, with a message. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Joint fits use all patterns for a scale or background value tied to another pattern. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Fits with strong low-angle asymmetry, or time-of-flight peaks without Lorentzian width, can end at a lower χ². `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A joint fit of a scan gives a shared zero shift or wavelength one value for all files. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- FullProf time of flight: 26.20 could read extinction wrongly and left it out of powder exports, so import or export again. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: natural Sm, Eu, Gd and Cd scatter neutrons with the real part of their scattering length only. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: Auto fit can be slow with several large datasets; turn off Show actions to speed it up. `desktop` <!-- interfaces: desktop -->
- Known limit: with Show actions on, Auto fit can use Free boxes, constraints or a new background it does not show. `desktop` <!-- interfaces: desktop -->
- Known limit: Save project as needs a new name, even after Replace; use Save to update the open project. `desktop` <!-- interfaces: desktop -->
- Known limit: a project made from an example without authors is saved with '.' as its author. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: the first save of a report with PDF can be refused just after its page opens; save it again. `desktop` `web` <!-- interfaces: desktop,web -->
- Known limit: reports saved with a Q or sin θ/λ axis may be called out of date. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Known limit: Stacked can stay empty in a narrow, low window; make the window larger. `desktop` `web` <!-- interfaces: desktop,web -->
- Known limit: on a Mac, quitting loses unsent assistant text, and a project closed with Reset may open again. `desktop` <!-- interfaces: desktop -->
- Known limit: save a project opened from a .zip or .h5 file before you leave edi open for days. `desktop` <!-- interfaces: desktop -->
- Known limit: Save tutorial files replaces files of the same name in the chosen folder without asking. `desktop` <!-- interfaces: desktop -->
- Known limit: in the CeO₂ round robin example, U ends at a negative value; set U and V to 0 and fix them. `desktop` `web` <!-- interfaces: desktop,web -->

## 🐞 Fixed

- ZIP and HDF5 archives saved with Keep linked open again. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Opening a project while another loads or during a lesson no longer closes the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Saved fits keep their patterns and the uncertainties of tied values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Pawley fits and time-of-flight calculations are faster. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Stop keeps the earlier values and results when you fit one of several experiments. `desktop` `web` <!-- interfaces: desktop,web -->
- Projects open after edits that remove fitted parameters. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Narrow tables show fewer digits, so values and uncertainties fit. `desktop` `web` <!-- interfaces: desktop,web -->
- Tables of atoms keep their first columns in view when you scroll sideways. `desktop` `web` <!-- interfaces: desktop,web -->
- Scan fits start faster and skip unreadable files. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Save protects changes made outside the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Fit results flag undetermined and unphysical values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The frame of a tutorial step surrounds the whole view it is about and no longer covers what it points at. `desktop` `web` <!-- interfaces: desktop,web -->
- The window opens at its last size, maximized if you closed it so, and its content fills it at once on a Mac. `desktop` <!-- interfaces: desktop -->
- On Windows, the app closes cleanly and keeps unsent assistant text; a last message about the earlier session can appear. `desktop` <!-- interfaces: desktop -->
