# Coming from 26.20

This page lists the changes of version 27.1 that can give your projects other numbers, that 26.20 cannot read, or that
stop a script. Keep a copy of a project you still need in 26.20 before you save it in 27.1.

## Results that can differ

### Fits

- **Combined.** The descent **Combined** replaces **Auto** and **Fast descent and ladder**. In a sequential fit of one
  experiment, a project set to **Fast descent and ladder** now fits each point that starts from the one before with fast
  descent alone, so these points can end at other values.
- **Le Bail.** The intensities now follow every step of the parameters, so a Le Bail fit can end at other values.
- **Auto fit with no Free box ticked.** It fits the profile, then the structure, then both together. A single crystal
  starts with the structure, and without a structure the run ends after the profile. It can also switch on an effect,
  such as extinction, and says so.
- **Auto fit with Free boxes ticked.** In the app, **Fit** is then an ordinary fit. The assistant and Python fit only the
  ticked parameters, but can try them in more than one order and keep the better result. **Show steps** tells what was
  tried.
- **Limits in Auto fit.** Auto fit tries to hold a fitted value that cannot be true, such as a negative B, at its limit. It
  does not judge values you keep fixed, and it does not always succeed: a run marked **Not physical** needs your look. An
  ordinary fit holds nothing. See [Auto fit](auto-fit.md).
- **Peak shape.** Fits with strong low-angle asymmetry, and time-of-flight fits whose Lorentzian width starts at zero,
  can end at a lower χ². A Lorentzian width that is negative at some angle is refused; before, the peaks there were
  left out without a message.
- **Extinction.** A fit that ended with no extinction starts the next one from there, no longer from a radius of 1.
- **Joint fits.** With one phase per pattern, a scale or background value tied to another pattern is fitted to all
  patterns; 26.20 used the first alone.
- **Joint fits of a scan.** A shared zero shift or wavelength is one value for all files; in 26.20 each file kept its own.

### Measured data and weights

- **No usable uncertainties.** When a powder data file has no uncertainties, or edi finds that they say nothing, as when
  all are zero, each point gets one from its counts: the square root of the intensity, but no less than a smallest value
  for points with next to no counts. Equal uncertainties in every row are often replaced too, but not always. A message
  says when the uncertainties of a file were replaced.
- **Points that were not measured.** Beside usable uncertainties, a zero or practically zero one marks a point that was
  not measured, and the point is left out of the fit. So is a point whose intensity is exactly 65535 or 4294967295, the
  values detectors write at masked points, whatever its uncertainty.
- **Older projects.** Points can be left out in the same way when you open a project of 26.20. Read the messages and
  compare the number of points. To get new uncertainties, load the original data file again.
- **Decimal commas.** A data file with numbers such as `10,02` and no other commas is read rightly; 26.20 took the comma
  as a separator. Load such a file again. A file that can be read both ways is refused.
- **FullProf patterns** are read whole and no longer cut at `Thmin` and `Thmax`.
- **Reflection files** are read up to their closing `0 0 0` row, as SHELX does. Split a file that was joined from several.

### Structures and scattering

- **Europium.** A plain `Eu` with a magnetic moment is taken as Eu²⁺ when neither an ion nor a form factor is given; 26.20
  took Eu³⁺. A message says so when the project opens. For Eu³⁺, choose that ion in the **Magnetic moments** table.
- **X-ray values.** Misprinted dispersion values are corrected for Ta at Cu, I at Fe and Co, Ca at Co and U at W
  wavelengths, and so are the form factors of Bi⁵⁺ and Ru⁴⁺.
- **Special positions.** Coordinates you enter rounded, such as 0.33 0.67 for ⅓ ⅔, can be moved onto the special position
  they stand for, with a message, and the atom is then counted with the right number per cell. To keep it elsewhere, name
  that Wyckoff letter.
- **Space groups.** F 4/m m m, C 4/m m m, C 42/m c m and C 6/m m m are read as tetragonal or hexagonal, not as
  orthorhombic. Open the original file again.
- **Magnetic structures.** A structure made in 26.20 from rounded coordinates, such as 0.3333 0.6667, can hold extra atoms
  and keeps them. Build it again from its crystal. In a structure given by its operators alone, such an atom could be
  counted more than once and now counts once, so its pattern can change without an edit.
- **Python with decimal commas.** In a script that set a language with decimal commas, 26.20 could read the magnetic form
  factors wrongly. The magnetic intensities are now right and can differ.
- **Constraints and weights written as single items.** 26.20 ignored a constraint or a joint-fit weight that a project
  file gives as single items instead of a table row. It now takes part in the fit.
- **Natural Sm, Eu, Gd and Cd** are not new here: as in 26.20, only the real part of their neutron scattering length is
  used. With the default scattering lengths Sm scatters nothing and Gd about a third of its coherent intensity.

### Projects of other programs

- **GSAS-II.** The values that GSAS-II fits are now free, and the scale and sample displacement of older versions are
  converted, so the first fit can differ.
- **FullProf, time of flight.** Extinction is read rightly for rhombohedral axes and for occupancies given as multiples.
  Import such a file again: a project saved from it before keeps the wrong value.
- **FullProf, X-ray with a sample displacement.** An export of 26.20 had other line positions. Export the project again.
- **FullProf, other powder exports of 26.20.** For time of flight they left out the extinction and the widths and shifts
  of the special reflections, and every data file had one point too many at its end. Export such projects again.
- **Now refused.** A FullProf file of a laboratory X-ray pattern with a sample displacement (`SyCos`) is not imported,
  because FullProf moves the lines by another rule. A cryspy file with a polarization correction (`_setup_K` not 0) is
  not imported either; 26.20 opened it and left the correction out.

## Projects and scans 26.20 cannot open

- **Combined.** A project whose descent was **Auto** or **Fast descent and ladder** is saved as **Combined**, and 26.20
  refuses it. In 27.1, choose **Fast descent** or **Ladder** before you save.
- **Surface roughness.** A project with a surface roughness is refused.
- **Isotopes.** 26.20 does not know most isotopes, such as ¹¹B and ⁷Li, and cannot calculate a structure that has them.
- **Scans.** 26.20 cannot continue a scan whose `results.csv` has the new columns `start.<column>`, which hold the values
  each fit started from.
- **Instrument files** end in `.edi` instead of `.cif`, with the same contents. 27.1 still loads the `.cif` ones.

The other way round, 27.1 opens projects of 26.20. An archive that 26.20 saved with **Keep linked** opens with **Data not
found**: choose **Locate file** or **Locate folder**.

A scan now leaves out files whose names begin with a dot, such as `.DS_Store` or `._run.xye`, unless the file pattern
begins with a dot too or a digit follows the dot. If a scan of 26.20 had fitted such files, **Reset** starts it afresh, but
it also removes the results so far.

## Python and command-line scripts to check

- **Background type.** Set the type first, then its points or terms. Another type removes those set before it, with a
  warning, so a script in the old order fits another background.
- **Uncertainty.** `uncertainty` is `None`, not `0.0`, when a parameter has none or it is unknown. Check for `None` before
  you calculate with it; `uncertainty_state` tells the two apart.
- **Saving.** `save_as` and `export_zip` refuse a name that exists, so a script stops on its second run. Give a new name,
  or rename or delete the earlier output.
- **Changed projects.** `save` refuses a project that another program changed. `project.save(overwrite=True)`, or
  `--overwrite` on the command line, saves over the changes.
- **Several banks.** A value set on an experiment with several banks is refused with the name of a bank to set it on.
  26.20 dropped it without a message.
- **Le Bail and Pawley.** A fit with no free parameter is refused.
- **Excluded regions.** `excluded_regions.auto_detect()` also returns the runs of points that were not measured, but
  stores only the others.
- **Auto fit reports.** The column `Stage` of the text table is now `Step`, and the reason of a row whose place another fit
  took ends with `higher_end`.
- **Scan results.** `results.csv` can have extra columns `start.<column>`, empty in older rows. Find columns by name, not
  by position.
- **Exit status of a scan.** `fit` can end with status 0 although files were skipped or nothing new was fitted. Read the
  summary it prints.
- **Options.** An option with an empty value, such as `--output ""`, is refused.
