## ➕ Added

- Save project as exports a TOPAS job, `project.inp` with one `.xye` per pattern, from the app, Python (`project.export`) and both command lines (`export`). `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Save project as exports a MAUD analysis, `project.par` with the pattern's points inside, from the app, Python (`project.export`) and both command lines (`export`). `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Save project as exports a Jana2020 powder job, `project.m50` with `.m40`, `.m41` and `.m90`, from the app, Python (`project.export`) and both command lines (`export`). `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Save project as exports a GSAS-II project, `project.gpx`, from the app, Python (`project.export`) and both command lines (`export`). `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- A surface roughness correction for flat samples measured in reflection, by Suortti's model or Pitschke's, with two parameters to fit. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A saved project records which parameters the last fit refined. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->

## 🔄 Changed

- The web app downloads faster: its files are built for size. `web` <!-- interfaces: web -->
- Lessons 5.7, 5.8 and 5.10, which repeat another program's results, moved from the tutorials to the verification cases. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- In Chrome and Edge, Create project and Save project as… choose the folder on your disk with the browser's folder picker, and the project folder is created inside it; a cloud folder still syncing gives a clear message. `web` <!-- interfaces: web -->
- In Python, another background type (`background.type` or `background_type`) removes the points, terms and constants set before it, as the app does, and a warning names what it removed. A script that set them before the type fits another background than in 26.20: set the type first. `py` <!-- interfaces: python -->
- The FullProf export writes a Chebyshev background whose interval is wider than the measured points for the measured range, so FullProf draws the same curve. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- The load dialog says how many files of a folder were left out, and Messages names them. `desktop` `web` <!-- interfaces: desktop,web -->
- A value you type or drag after a fit has no standard uncertainty any more, nor has what symmetry or a constraint sets from it; the fit's results stay and are marked as changed since the fit, with the names of the changed values. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- A parameter that the data cannot determine shows "undetermined" instead of an uncertainty. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- When you change the magnetic space group and the parent group in the project no longer fits it, the parent is replaced and Messages names it. `desktop` `web` <!-- interfaces: desktop,web -->
- A Lorentzian peak width that is negative at some angle is refused with a message that names the parameters, and a fit steps around it; before, the peaks there were dropped without a word. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->

## 🐞 Fixed

- Save no longer replaces what another program changed in the project, or removes the other files of a `.zip`, without asking: the app names the files and offers Save as…, Overwrite and Cancel, Python has `project.save(overwrite=True)`, and the commands `fit` and `undo` have `--overwrite`; a fit stopped this way is kept in a new folder beside the project. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Opening a project says which comments and unknown items of its files a save does not keep. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- On Windows, the structure view draws bonds, axes and other cylinders again. `desktop` <!-- interfaces: desktop -->
- After a fit, a cell length the file writes in full is shown rounded by its uncertainty, like every other parameter. `desktop` `web` <!-- interfaces: desktop,web -->
- After a fit is undone or the project is saved, a value tied by symmetry or a constraint keeps the standard uncertainty of the value it follows, not none. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A duplicated experiment or structure, and a second data file loaded as a new experiment, no longer show the R factors, uncertainties and result rows of the earlier fit. `desktop` `web` `py` <!-- interfaces: desktop,web,python -->
- A field shows one help pop-up at a time. `desktop` `web` <!-- interfaces: desktop,web -->
- Saving a project keeps a linked web series linked instead of copying it. `desktop` `web` <!-- interfaces: desktop,web -->
- A web address whose file is missing gives a clear message. `desktop` `web` <!-- interfaces: desktop,web -->
- A closed magnetic search no longer blocks the next one. `desktop` `web` <!-- interfaces: desktop,web -->
- The load window refuses a DIFC of zero or less, as loading does. `desktop` `web` <!-- interfaces: desktop,web -->
- Closing a project while its scan view is shown no longer reports an error. `desktop` `web` <!-- interfaces: desktop,web -->
- The evolution chart's filter says All experiments when there are no banks. `desktop` `web` <!-- interfaces: desktop,web -->
- Stop keeps its small icon beside Auto fit. `desktop` `web` <!-- interfaces: desktop,web -->
- GSAS instrument files with non-English characters load on Windows. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- Lesson 5.6 draws its measured versus calculated chart with EasyDiffraction's own view, so it needs no extra package. `py` <!-- interfaces: python -->
- From folder with Copy ticked copies every file into the project. `desktop` <!-- interfaces: desktop -->
- The app no longer closes unexpectedly when a second project is opened while the first one is still loading. `desktop` `web` <!-- interfaces: desktop,web -->
- The assistant opens the Extra tab when it sets the peak cutoff. `desktop` <!-- interfaces: desktop -->
- Reports and exported CIF files name the release version, and saved reports stay current after an update. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- With software drawing, the sidebar tables show current values after a fit. `desktop` <!-- interfaces: desktop -->
- Reflection tables keep the h k l columns in view. `desktop` `web` <!-- interfaces: desktop,web -->
- Lesson pages offer Open in Google Colab again. `py` <!-- interfaces: python -->
- Lessons 1.3, 2.5 and 3.1 match what the app shows, and lessons use fit and free throughout. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A project whose linked data folder was moved, renamed or deleted opens, names the folder and offers Locate folder. `desktop` <!-- interfaces: desktop -->
- A project whose experiments have no measured data names them when it opens and on the Fit button, and each experiment can load its data file again. `desktop` `web` <!-- interfaces: desktop,web -->
- FullProf files whose resolution comes from an .irf file (Res=1), whose space group is given by number or whose peak shape is set per phase import. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- FullProf time-of-flight files whose phases refine their own Gaussian or Lorentzian widths, such as FullProf's WISH example, import. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A GSAS data file whose header's first bin width differs slightly from its x values loads; the x values win. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- The load menus for measured data and instrument files each have one GSAS / GSAS-II entry. `desktop` `web` <!-- interfaces: desktop,web -->
- In a narrow window, the Load online results show fewer columns with whole titles instead of cutting the last ones. `desktop` `web` <!-- interfaces: desktop,web -->
- In Chrome and Edge, Save no longer overwrites a project on your disk that another tab or program changed since you opened it; it says so and keeps the version on the disk. `web` <!-- interfaces: web -->
- In Chrome and Edge, Save no longer removes hidden files and folders, such as a `.git`, or a `build` folder from a project folder on your disk. `web` <!-- interfaces: web -->
- Adding or reordering experiments while collection data downloads no longer stops the others from getting their data. `desktop` `web` <!-- interfaces: desktop,web -->
- A linked NeXus series downloaded with Download shows every pattern afterwards. `desktop` `web` <!-- interfaces: desktop,web -->
- A fit's result records the parameters it varied with their uncertainties, and the marks on them stay after you fix or free parameters. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- In Python, a parameter without an uncertainty gives `None` instead of `0.0`, and `uncertainty_state` tells an unknown uncertainty from none. `py` <!-- interfaces: python -->
- Points with an uncertainty of zero, which were never measured, are left out of the fit when data load, and the app, Python and command lines say so. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A project saved for FullProf no longer ends with an extra point of zero counts, which FullProf fitted as measured. `desktop` `py` `cli-py` `cli` <!-- interfaces: desktop,python,cli-python,cli-standalone -->
- A constraint, alias, joint-fit weight or similar row written as single items is read. Until 26.20 it was ignored and lost at the next save: check such files. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- FullProf laboratory X-ray files with a sample displacement (`SyCos`) are refused: its angle rule was read wrongly. Export again a project exported before. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Five more settings of a FullProf file that change the pattern are read or refused by name: `Ilo`, `Ste`, `Cor`, `Sent0` and `Nor`. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A measured FullProf pattern is read whole, as FullProf fits it. Until 26.20 it was cut at `Thmin` and `Thmax`. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- FullProf X-ray projects: the import says when FullProf's f' and f'' of the nearest tube line matter, and the export writes EasyDiffraction's values. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Renaming an atom of a magnetic structure with symmetry modes no longer stops the project from being saved. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- A magnetic structure keeps its parent when an atom of the parent is renamed. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- On the Python command line, `--output sub/../result` leaves no empty folder `sub`, and an existing output is refused before the fit starts. `cli-py` <!-- interfaces: cli-python -->
- An atom written at another equivalent point of its special position, or at rounded coordinates such as 0.3333 0.6667, is placed and counted correctly, so the pattern of such a structure can change. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Space groups named F 4/m m m, C 4/m m m, C 42/m c m or C 6/m m m are read as tetragonal or hexagonal groups instead of orthorhombic ones. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Seven X-ray table values misprinted in the source are corrected: the dispersion of Ta at Cu, I at Fe and Co, Ca at Co and U at W wavelengths, and the form factors of Bi5+ and Ru4+. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Turning a magnetic structure into a crystal keeps the same crystal, or says why it cannot. `desktop` `web` <!-- interfaces: desktop,web -->
- A change of a magnetic structure's setting turns its size axis and strain terms with the axes, so the pattern stays the same. `desktop` `web` <!-- interfaces: desktop,web -->
- In magnetic settings with a reversed axis, fitted coordinates are saved with the right sign. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Magnetic space groups with two origin choices use choice 2, as the magnetic tables do. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- Fits with strong low-angle asymmetry, and time-of-flight fits whose Lorentzian width starts at zero, follow the right slope. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
- When the default fit tries a second way to the minimum, it reports the result with the lower chi-square. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
