<!-- The notes of the next release from dev (ADR-0072), one line per change under ## Added, ## Fixed or ## Changed. -->
<!-- Example line: - What the user can now do `desktop` `web` followed by the comment interfaces: desktop,web -->
<!-- Interfaces and tags: desktop, web, python (py), cli-python (cli-py), cli-standalone (cli). Emptied after each release. -->

## Added

- Try test builds through **Include test builds** in the desktop updater or Maintenance Tool. `desktop` <!-- interfaces: desktop -->
- Follow tutorials from your first pattern and fit to magnetic structures and several datasets. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Compare magnetic irreps and edit symmetry mode amplitudes for supported structures offline. `desktop` `web` <!-- interfaces: desktop,web -->

## Changed

- The desktop assistant runs the same checked fitting stages for a given project with ChatGPT, Claude or GitHub Copilot. `desktop` <!-- interfaces: desktop -->
- Loading measured data asks for missing calibration and offers to set excluded regions, background and scale where relevant. `desktop` `web` <!-- interfaces: desktop,web -->
- Choose Solid, Light or Technical icons in **Preferences → Appearance**. `desktop` `web` <!-- interfaces: desktop,web -->
- Calculate patterns and run fits in parallel in the web app. `web` <!-- interfaces: web -->
- Automated checks exercise desktop workflows and compare browser results with reference data. `desktop` `web` <!-- interfaces: desktop,web -->
