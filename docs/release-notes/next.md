## ➕ Added

- Undo and redo edits and the first data load. `desktop` `web` <!-- interfaces: desktop,web -->
- Open GSAS, MAUD, TOPAS, Jana2006 and Jana2020 projects. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Export powder projects to TOPAS, MAUD, GSAS-II and Jana2020. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Load Bruker, PANalytical, Rigaku, STOE and older ILL data, and choose how files become experiments. `desktop` `web` <!-- interfaces: desktop,web -->
- Fit X-ray surface roughness, and use isotopes such as ¹¹B and ⁷Li in neutron fits. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- See what Auto fit tried, kept or took back, or watch it work. `desktop` `web` <!-- interfaces: desktop,web -->
- Recover an unsaved project after the app closes unexpectedly. `desktop` <!-- interfaces: desktop -->
- Pick atoms in a periodic table, and save patterns as CSV or a structure as CIF. `desktop` `web` <!-- interfaces: desktop,web -->

## 🔄 Changed

- Auto fit chooses what to free when nothing is ticked, and marks values that cannot be true. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- Combined replaces Auto and Fast descent and ladder; scans that used Fast descent and ladder can end at other values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Le Bail and joint fits are improved and can end at other values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Patterns can change: corrected X-ray values of some elements, Eu²⁺ for a magnetic Eu, and atoms given at an equivalent point. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Data without usable uncertainties get counting errors, and masked points are left out. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- After loading or replacing data, choose Joint again. `desktop` `web` <!-- interfaces: desktop,web -->
- Instrument files end in .edi. 26.20 cannot open projects saved with Combined or other new features. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Import or export FullProf time-of-flight projects with extinction again. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->

## 🐞 Fixed

- Archives with linked data open again, and saved fits keep their patterns and uncertainties. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Opening a project while another loads no longer closes the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Independent fits, and measured beside simulated data, keep every size and strain coefficient. Check fixed values and fit such 26.20 projects again. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- FullProf magnetic phases with an I, F, A, B, C or R lattice lost atoms on import, so peaks were too weak. Import such projects again. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Pawley, time-of-flight and scan fits are faster. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Stop keeps your earlier values, and Save protects changes made outside the app. `desktop` `web` <!-- interfaces: desktop,web -->
- Tables fit narrow windows, and the window opens at its last size. `desktop` <!-- interfaces: desktop -->
