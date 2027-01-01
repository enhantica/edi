# What changed, in detail

The notes in the app name the main changes. This page has all of them.

## Added

- Undo and redo edits and the first data load, but not replaced or removed data, Reset or a scan fitted again.
- Open GSAS, MAUD, TOPAS, Jana2006 and Jana2020 projects.
- Load Bruker, PANalytical, Rigaku, STOE and older ILL data, with their wavelengths where given.
- Export supported powder projects to TOPAS, MAUD, GSAS-II and Jana2020; the Jana2020 files are not yet tried in Jana2020.
- Fit X-ray surface roughness with the Suortti or Pitschke model.
- Use isotopes such as ¹¹B and ⁷Li in neutron fits.
- Pick atoms in a periodic table with isotope abundances and neutron scattering data.
- Recover an unsaved project after the app closes unexpectedly.
- Show steps explains what Auto fit tried, kept or took back.
- With Show actions on, watch Auto fit work and set the values it holds in their fields.
- Save measured and fitted patterns as CSV, or the shown structure as CIF.

## Changed

- With no Free box ticked, Auto fit adjusts the profile and, with a structure, then the structure and both; a single crystal has no profile step.
- Auto fit tries to hold fitted values that cannot be true, such as a negative B, at their limit; Not physical marks the rest.
- Combined replaces Auto and Fast descent and ladder; scans that used Fast descent and ladder can end at other values.
- Le Bail updates the intensities at each fit step, so it can end at other values.
- Editing a fitted value clears its uncertainty and marks the result as changed.
- Choose how data files become experiments, and enter a missing wavelength or time-of-flight calibration.
- Instrument files now end in .edi, and older .cif files still load.
- Constraints and Excluded regions apply when you leave a complete row, and an invalid row explains why.
- 26.20 cannot open projects saved with Combined or surface roughness, use most isotopes, or continue scans with start columns in results.csv.
- Powder data without usable uncertainties get counting errors when you load them.
- Powder points with a detector mask value, or a zero uncertainty beside usable ones, are left out of the fit.
- A plain Eu with a moment is Eu²⁺, no longer Eu³⁺, unless an ion or form factor is given, so its magnetic pattern changes.
- Patterns change where misprinted X-ray values of Ta, I, Ca, U, Bi⁵⁺ and Ru⁴⁺ are corrected.
- Rounded coordinates you enter, such as 0.33 0.67, can be moved onto the special position, with a message.
- Joint fits use all patterns for a scale or background value tied to another pattern.
- Fits with strong low-angle asymmetry, or time-of-flight peaks without Lorentzian width, can end at a lower χ².
- A joint fit of a scan gives a shared zero shift or wavelength one value for all files.
- FullProf time of flight: 26.20 could read extinction wrongly and left it out of powder exports, so import or export again.
- Loading or replacing data sets the analysis to Single; choose Joint again for a joint fit.

## Fixed

- ZIP and HDF5 archives saved with Keep linked open again.
- Opening a project while another loads or during a lesson no longer closes the app.
- Saved fits keep their patterns and the uncertainties of tied values.
- Pawley fits and time-of-flight calculations are faster.
- Stop keeps the earlier values and results when you fit one of several experiments.
- Fitted Stephens and harmonics coefficients return to the project after independent fits and beside a simulated experiment; 26.20 left them at their start values and could change a fixed coefficient, so check the fixed ones and fit such projects again.
- Projects open after edits that remove fitted parameters.
- Narrow tables show fewer digits, so values and uncertainties fit.
- Tables of atoms keep their first columns in view when you scroll sideways.
- Scan fits start faster and skip unreadable files.
- Save protects changes made outside the app.
- Saving a scan whose data stay linked is quick for any number of files; copying them shows progress and can be stopped.
- Save project as leaves out fit results that earlier versions set aside; opening a project clears those it no longer needs.
- Fit results flag undetermined and unphysical values.
- The frame of a tutorial step surrounds the whole view it is about and no longer covers what it points at.
- The window opens at its last size, maximized if you closed it so, and its content fills it at once on a Mac.
- On Windows, the app closes cleanly and keeps unsent assistant text; a last message about the earlier session can appear.
- edi calc works for a scan whose data are linked from a collection, and --output leaves the project as it was.
- Atoms given at another equivalent point of their position are calculated correctly, so their pattern can change.

## Known limits

- Points with an intensity of zero or below are left out of the fit, even with a valid uncertainty.
- A CIF data file that gives weights instead of uncertainties is read with the weights as uncertainties; give it a column of uncertainties.
- A FullProf data file with only start, step and end above its intensities can load as one or two points; import the .pcr project instead.
- A new space group can move atoms that stand on special positions; check them after the change.
- A fit of your own can stop when you click New session or Disconnect in the assistant after an Auto fit with Show actions. The assistant then takes no messages until you open the project again.
- A project saved and opened again can give a slightly different χ², as fixed values are saved with six digits.
- Natural Sm, Eu, Gd and Cd scatter neutrons with the real part of their scattering length only.
- On a Mac, the picture can stand still for up to two seconds while a project opens.
- Auto fit can be slow with several large datasets; turn off Show actions to speed it up.
- With Show actions on, Auto fit can use Free boxes, constraints or a new background it does not show.
- A change in the Text tab that is not applied before a fit puts the old values back when you apply it afterwards; apply it first.
- Do not save the same project from two computers at the same time.
- Open a project by its real folder, not through a link to it; a save may not reach the real folder.
- Save project as needs a new name, even after Replace; use Save to update the open project.
- A project made from an example without authors is saved with '.' as its author.
- The first save of a report with PDF can be refused just after its page opens; save it again.
- Reports saved with a Q or sin θ/λ axis may be called out of date.
- Stacked can stay empty in a narrow, low window; make the window larger.
- On a Mac, quitting loses unsent assistant text, and a project closed with Reset may open again.
- Save a project opened from a .zip or .h5 file before you leave edi open for days.
- Save tutorial files replaces files of the same name in the chosen folder without asking.
- In the CeO₂ round robin example, U ends at a negative value; set U and V to 0 and fix them.
