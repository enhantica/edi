# Rietveld, Le Bail and Pawley

Each structure has a calculation method. It says where the intensity of each reflection comes from: from the atoms
(Rietveld) or from the measured pattern (Le Bail and Pawley). The method belongs to the structure, so one pattern can
mix them: a Rietveld main phase beside a Le Bail impurity, for example.

## What each method needs and gives

| Method | Needs | Gives | Use it to |
|---|---|---|---|
| **Rietveld**, the default | Cell, space group, atom sites with displacements (and moments), peak profile, background | The structure, phase scales, weight fractions and R<sub>Bragg</sub> | Fit the structure |
| **Le Bail** | Cell, space group, peak profile, background | The cell, profile and background, and one intensity per reflection, without an s.u. | Settle the cell and profile before Rietveld; test a space group or a propagation vector |
| **Pawley** | The same as Le Bail | The same, with an s.u. for every fitted intensity (held ones have none) | Extract intensities with their uncertainties, for example for structure solution |

- **Le Bail** shares the measured counts out between the reflections after each fit step. It is fast and stable.
  Its intensities have no uncertainties and do not count as fitted parameters.
- **Pawley** fits every intensity as a parameter. When every intensity of a Pawley structure in an experiment is held,
  as for a FullProf phase with fixed relative intensities (see below), they all stay held and the structure's phase
  scale can be fitted instead, when its free mark is set. Fitted Pawley intensities give uncertainties, but it is slower and less stable where
  peaks overlap. No intensity goes below zero. Reflections that always sit at the same position share one value.
- **Neither** gives a phase scale, weight fractions, R<sub>Bragg</sub> or R<sub>F</sub>. The scale of a Le Bail structure, or of a
  Pawley structure whose intensities are fitted, cannot be fitted; a Pawley structure with all its intensities held
  fits its scale.

## Le Bail first, then Rietveld

A good way to start on a new pattern:

1. Load the structure, for example from a CIF with its atoms.
2. Switch it to **Le Bail** and fit the cell, peak profile, background and zero.
3. Switch back to **Rietveld**. Every atom, displacement and moment from the CIF is still there. The phase scale gets
   a new start from the pattern, so the fit does not start from a meaningless scale.
4. Free the atoms you want and continue the fit from the Le Bail cell and profile.

Switching never changes the atoms. Under Le Bail or Pawley they stay saved with the structure, free marks included,
and the fit leaves them out; save, reopen and switch back, and they are all there. A structure without atoms can be
fitted with Le Bail or Pawley too, but an export that needs atoms still refuses it.

## Where to set it

- **App:** on **Structure → Main**, the **Calculation** column of the **Structures** table. **Undo** reverses a
  switch. The column is disabled, with the reason in its tooltip, for a structure linked to a single-crystal or
  total-scattering experiment: Le Bail and Pawley are for powder diffraction.
- **Python:** `structure.calc_method = 'le_bail'` (or `'pawley'`, `'rietveld'`). A method the structure cannot take
  raises a `ValueError` with the reason. `experiment.extracted_intensities` lists the extracted values, read-only.
- **Command line:** no option. `edi fit` reads the method from the project and saves the extracted intensities with
  it.

## What changes on the pages

For a Le Bail or Pawley structure:

- The **Atom sites**, **Atomic displacement** and **Magnetic moments** groups on the Structure page are hidden. Their
  values are kept.
- In **Linked structures**, the scale's free box is disabled with the reason (except for a Pawley structure with
  all its intensities held, whose scale can be fitted), and the experiment shows every weight
  fraction as "—".
- In **Reflections**, on the Experiment page's **Info** tab for a powder experiment, the rows show **F² extracted**, and for Pawley its **s.u.**, in place of the calculated F, F²
  and |F_M⊥|². The values are in the units of F² calc, so they compare directly with a Rietveld F².
- R<sub>Bragg</sub>, R<sub>F</sub> and the magnetic R show "—" in the **Least-squares fit results** window.
- Le Bail and Pawley intensities have no rows on the Analysis page: they are fitted, or, for a Pawley structure
  with all of them held, kept at their values. The status bar counts
  the Analysis page's rows and names the intensities after them, for example "27 in this fit (25 free, 2 fixed) + 247
  intensities", with "(extracted)" after a Le Bail count. The **Least-squares fit results** window has an **Extracted
  intensities** row, and the reduced χ² counts fitted Pawley intensities in its degrees of freedom. The Analysis page
  also leaves out the structure's atom sites, displacements and moments, and its link's scale unless it can be
  fitted, which these fits do not use. They come back when you switch to Rietveld.

## Fits and files

- **A fit needs at least one free parameter**, as for Rietveld: the intensities alone do not count. With every
  parameter fixed, **Fit** in the app shows a wand and offers **[Auto fit](auto-fit.md)**; Python and the command line refuse the fit
  with "no free parameters".
- **Joint fits** share the cell; each experiment keeps its own intensities.
- **Sequential scans** carry the intensities from one dataset to the next. Each dataset's values are saved in
  `analysis/results_intensities.csv`, and `analysis/results_intensity_counts.csv` says how many each structure has in
  each experiment, so a resumed scan continues where it stopped. The app draws each dataset with its own
  intensities, also while it follows a running scan. If either file is lost or cut, the dataset shows an error
  instead of values, and Continue refuses until Reset starts the scan over.
- **Magnetic structures** use the reflections of their magnetic group, whatever the moments are. Where a magnetic
  reflection falls on a nuclear one, as for a zero propagation vector, the two cannot be told apart.
- **Files:** the structure block holds `_structure.calc_method le_bail` (or `pawley`); it is left out for Rietveld.
  The experiment file holds the extracted intensities in an `_extracted_intensity` loop, one row per structure and
  reflection, and the next fit starts from them. On the Text tab they show under **Everything**, read-only: a text you
  apply keeps them and cannot give, free, hold or delete them. A project file in which you edited them by hand opens as
  before. A space group of higher symmetry can make two of them one reflection: chosen on the **Main** tab it joins them
  to their mean, and typed on the Text tab it is refused, with the two reflections named. The report writes the standard `_pd_calc.method` and
  `_refln.F_squared_meas`.
- **FullProf:** a phase with `Jbt=2` imports as Le Bail, with its atoms when it has any, and a Le Bail structure exports
  as `Jbt=2`. A magnetic one exports without its atoms, with the reflections of its magnetic group in a reflection
  file beside the `.pcr` and the group itself in comment lines, and imports back the same way. FullProf's own `.new`
  file after a run drops those lines, so it imports under the plain space group without the magnetic-only
  reflections. FullProf has no Pawley mode, so a Pawley structure does not export.
- **FullProf fixed intensities:** a phase with fixed relative intensities (`Jbt=3` with its `Irf=2` intensity file, in
  a constant-wavelength neutron powder pattern with `Ilo=0`) imports as a Pawley structure with every intensity held.
  Each held value is the file's intensity divided by the reflection's multiplicity and the Lorentz factor at the
  starting cell, an F² in the units of the **Reflections** table, and has no s.u. The phase scale keeps its FullProf
  codeword, so it is fitted when that codeword frees it.
- **cryspy:** the export writes Rietveld phases only, so it refuses a Le Bail or Pawley structure.

Two example projects show the methods: `docs/user/cli/pd-xray-cwl_ceo2-round-robin` (Le Bail, an instrument fitted on a
standard) and `docs/user/cli/pd-xray-cwl_sucrose-11bm` (Pawley, without atoms).
