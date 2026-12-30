# Coming from 26.20

This page lists the changes of version 27.1 that can give your projects other numbers, that 26.20 cannot read, or that
stop a script. Keep a copy of a project you still need in 26.20 before you save it in 27.1.

## Results that can differ

### Fits

- **Combined.** The descent **Combined** replaces **Auto** and **Fast descent and ladder**. In a sequential fit of one
  experiment, a project set to **Fast descent and ladder** now fits each point that starts from the one before with fast
  descent alone, so these points can end at other values.
- **Le Bail.** The intensities now follow every step of the parameters, so a Le Bail fit can end at other values.
- **Auto fit with no Free box ticked.** It fits the profile, then the structure, then both together, and tries
  extinction, surface roughness and absorption where they can apply. Without a structure it stops after the profile.
- **Auto fit with Free boxes ticked.** The assistant and Python fit exactly the ticked parameters, all at once and then
  again with the scales first, and keep the better result. In the app, **Fit** is then an ordinary fit.
- **Limits in Auto fit.** At its end a negative B, scale or peak width and a peak mixing outside 0 to 1 are held at their
  limit, whether or not you ticked boxes. An ordinary fit holds nothing. See [Auto fit](auto-fit.md).
- **Peak shape.** Fits with strong low-angle asymmetry, and time-of-flight fits whose Lorentzian width starts at zero,
  can end at a lower χ². A Lorentzian width that is negative at some angle is refused; before, the peaks there were
  left out without a message.
- **Extinction.** A fit that ended with no extinction starts the next one from there, no longer from a radius of 1.
- **Joint fits.** With one phase per pattern, a scale or background value tied to another pattern is fitted to all
  patterns; 26.20 used the first alone.
- **Joint fits of a scan.** A shared zero shift or wavelength is one value for all files; in 26.20 each file kept its own.

### Measured data and weights

- **No usable uncertainties.** When a data file has no uncertainty column, or all its values are the same, zero or tiny,
  each point gets the square root of its intensity. In a two-column file, points with an intensity below 1 had an
  uncertainty of 1 before.
- **Points that were not measured.** Beside usable uncertainties, a zero or practically zero one marks a point that was
  not measured, and the point is left out of the fit. So is a point whose intensity is exactly 65535 or 4294967295, the
  values detectors write at masked points, whatever its uncertainty.
- **Load the data again** in an older project if all their uncertainties are the same, zero or tiny. The project keeps the
  old weights until you do.
- **Decimal commas.** A data file with numbers such as `10,02` is read rightly; 26.20 took the comma as a separator. Load
  such a file again.
- **FullProf patterns** are read whole and no longer cut at `Thmin` and `Thmax`.
- **Reflection files** are read up to their closing `0 0 0` row, as SHELX does. Split a file that was joined from several.

### Structures and scattering

- **Europium.** A plain `Eu` with a magnetic moment is taken as Eu²⁺; 26.20 took Eu³⁺. For Eu³⁺, choose that ion as the
  atom type. A message names the ion when the project opens.
- **X-ray values.** Misprinted dispersion values are corrected for Ta at Cu, I at Fe and Co, Ca at Co and U at W
  wavelengths, and so are the form factors of Bi⁵⁺ and Ru⁴⁺.
- **Special positions.** An atom within 0.05 Å of its special position, such as one at 0.33 0.67, is moved onto it, with a
  message, and is counted with the right number of atoms per cell. To keep it elsewhere, name that Wyckoff letter.
- **Space groups.** F 4/m m m, C 4/m m m, C 42/m c m and C 6/m m m are read as tetragonal or hexagonal, not as
  orthorhombic. Open the original file again.
- **Magnetic structures.** A structure made in 26.20 from rounded coordinates, such as 0.3333 0.6667, can hold extra atoms
  and keeps them. Build it again from its crystal.
- **Natural Sm, Eu, Gd and Cd** are not new here: as in 26.20, only the real part of their neutron scattering length is
  used, so Sm scatters nothing and Gd about a third of its intensity.

### Projects of other programs

- **GSAS-II.** The values that GSAS-II fits are now free, and the scale and sample displacement of older versions are
  converted, so the first fit can differ.
- **FullProf, time of flight.** Extinction is read rightly for rhombohedral axes and for occupancies given as multiples.
  Import such a file again: a project saved from it before keeps the wrong value.
- **FullProf, X-ray with a sample displacement.** An export of 26.20 had other line positions. Export the project again.

## Projects and scans 26.20 cannot open

- **Combined.** A project whose descent was **Auto** or **Fast descent and ladder** is saved as **Combined**, and 26.20
  refuses it. In 27.1, choose **Fast descent** or **Ladder** before you save.
- **Surface roughness.** A project with a surface roughness is refused.
- **Isotopes.** 26.20 does not know most isotopes, such as ¹¹B and ⁷Li, and cannot calculate a structure that has them.
- **Scans.** 26.20 cannot continue a scan saved by 27.1. The results file `results.csv` has new columns with the values
  each fit started from.
- **Instrument files** end in `.edi` instead of `.cif`, with the same contents. 27.1 still loads the `.cif` ones.

The other way round, 27.1 opens projects of 26.20. An archive that 26.20 saved with **Keep linked** opens with **Data not
found**: choose **Locate file** or **Locate folder**. A scan that fitted files whose names begin with a dot must be reset,
as these files are no longer part of it, unless a digit follows the dot.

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
- **Scans.** `fit` ends with status 0 when it fitted at least one file, even if it skipped others, and with 1 when it fitted
  none. Read its notes for the skipped files.
- **Options.** An option with an empty value, such as `--output ""`, is refused.
