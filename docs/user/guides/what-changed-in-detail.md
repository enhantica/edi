# What changed, in detail

The notes in the app name the main changes. This page has all of them, the newest version first.

## Version 27.1

### Added

- A project whose files you edited by hand opens, or edi names the file, the item and its line. Items edi does not read, such as a misspelt setting, are listed with their lines, as the next save drops them from the structure, experiment and analysis files.
- A message warns when neutron scattering by Gd, Sm, Eu or Cd, or by some isotopes, is calculated too weak. The calculation itself is as before.
- A FullProf time-of-flight project that uses the term Dtt_1overD opens with a message: edi keeps the value but does not use it, so peaks are shifted.
- Load powder CIF files that give weights: the uncertainties are 1/√weight, and points of weight 0 are left out.
- Load FullProf data given by a start, a step and an end. A scan does not take such files.
- In the desktop app, Save project as and Save a copy can replace a .zip or NeXus project after you confirm it; the earlier file goes to the trash, or stays beside the new one where there is no trash. Folders are never replaced.
- Home shows snow around the logo in January.

### Changed

- Stephens, platelet, needle and harmonics coefficients, and those of FullProf's quadratic form, have plain units, such as Å⁻⁴. Older projects are converted when they open, with their uncertainties, constraints and results, and their fits stay the same. The spheroid and the ellipsoid in µm are as before.
- Once saved in 27.1, a project with such a coefficient does not open in 26.21 or older; those versions name the file. Keep a copy if you still need it there.
- A constraint can no longer tie a B to a U. A project that has one opens with a warning, and is not calculated, fitted or saved until you change the constraint, switch it off or remove it.
- Points at or below zero count in the fit when they have an uncertainty, in scans too. Without one they are left out, as before. Results can move when you load data again or run a scan.
- Reset a scan begun in 26.21 or older before you go on with it, so that all its files are fitted with the same points.
- A file of a scan that holds only zero counts is shown and named in Messages; no fit uses it.
- Auto fit ties the scale of a magnetic phase to the nuclear one only where χ² rises by no more than 2 %, and names the datasets where it does not.
- A fit result also reads Outdated after you exclude other points, change a weight of a joint fit or remove a fitted experiment, also after the project is opened again. For a result saved by 26.21 or older edi cannot know this until the next fit. After a change of a fixed value or the model it does so while the project is open.
- Saving no longer changes the figures of an outdated result.
- A message says when loading data or opening a project replaces a fitted background by a new automatic estimate.
- Removing an experiment, a structure or a row, or choosing another model, also removes the constraints and aliases that use what goes, and says so. In the app, a phase whose size, strain or texture an alias uses is still kept.
- Setting a phase's size and strain to None puts its values to 0, and Undo brings them back.
- A window too small for both shows either the chart or the sidebar; a new button in the app bar changes between them.
- The report lists every fitted value with its uncertainty in its own group, magnetic moments, form factors and values fixed after the fit included.
- Values you enter keep all their digits when saved; before, a value without an uncertainty was cut to six. A project opened again gives the same fit.
- Numbers below 0.0001 are shown with a power of ten.
- When data are loaded again, a fitted time-of-flight calibration stays. Messages names what was kept and what the file replaced.
- Time-of-flight banks loaded together start with the highest detector angle. Saved projects keep their order.
- Intensities a Le Bail or Pawley fit extracted are read-only on the Text tab.
- A tutorial step opens a closed group itself, and its card keeps its place once it is shown.
- Many examples start their fits from other values than in 26.21.
- The Maintenance Tool lists the download size and the size on disk of each part.

### Fixed

- The Project page shows in about half the time when a project opens; measured on Linux.
- Saving a scan whose data stay linked no longer reads every data file; copying them shows the progress and can be stopped.
- Save project as leaves out fit results that earlier versions set aside; opening a project clears those it no longer needs.
- edi calc works for a scan whose data are linked from a collection, and --output leaves the project as it was.
- A scan that was cut off while writing a row of its results continues; 26.21 refused it.
- FullProf projects with a magnetic phase on a centred lattice open with all its atoms.
- A table of many atoms opens without the seconds of waiting it took before.
- A project opened from a .zip or NeXus file can stay open for days: the system no longer clears its working files.
- A project opened through a link to its folder is saved in the real folder.
- A project without authors is saved without them, no longer with '.' as its author.
- Save tutorial files never replaces a file of yours; the step names the file in the way.
- On a Mac, quitting keeps the assistant's conversation and the message you were writing.

## Version 26.21

### Added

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

### Changed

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

### Fixed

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
- Fit results flag undetermined and unphysical values.
- The frame of a tutorial step surrounds the whole view it is about and no longer covers what it points at.
- The window opens at its last size, maximized if you closed it so, and its content fills it at once on a Mac.
- On Windows, the app closes cleanly and keeps unsent assistant text; a last message about the earlier session can appear.
- Atoms given at another equivalent point of their position are calculated correctly, so their pattern can change.

## Known limits

- Points with an intensity of zero or below are left out of the fit when the file gives no uncertainty for them.
- A FullProf data file with a start, a step and an end whose intensities stand two or three to a line is read as columns; import the .pcr project instead.
- A new space group can move atoms that stand on special positions; check them after the change.
- A fit of your own can stop when you click New session or Disconnect in the assistant after an Auto fit with Show actions. The assistant then takes no messages until you open the project again.
- Natural Sm, Eu, Gd and Cd scatter neutrons with the real part of their scattering length only.
- FullProf's time-of-flight term Dtt_1overD is kept but not used.
- On a Mac, the picture can stand still for up to two seconds while a project opens.
- Auto fit can be slow with several large datasets; turn off Show actions to speed it up.
- With Show actions on, Auto fit can use Free boxes, constraints or a new background it does not show.
- A change in the Text tab that is not applied before a fit puts the old values back when you apply it afterwards; apply it first.
- Do not save the same project from two computers at the same time.
- Save project as needs a new name for a folder, even after Replace; use Save to update the open project.
- The first save of a report with PDF can be refused just after its page opens; save it again.
- Reports saved with a Q or sin θ/λ axis may be called out of date.
- Stacked can stay empty in a narrow, low window; make the window larger.
- On a Mac, a project closed with Reset may open again.
