# 0114. Le Bail and Pawley fits

- **Status:** Accepted
- **Date:** 2026-11-28
- **Implementation:** 🟡 Partially implemented — all but Le Bail in a joint fit of a scan (decision 6)
- **Priority:** High
- **Forward constraint (binding on new features):** which calculation methods a structure may take, the switch and
  what a fit can free under each come from crysta (`calc_method_options`, `set_calc_method`, the fit marks of
  ADR-0053), reached through one core function each; no surface lists methods or keeps its own rule. A project whose
  structures are all Rietveld opens, fits and saves as before.

## Context

Users asked to switch between Rietveld and Le Bail, for single and sequential fits (feedback #141). Rietveld takes each
reflection's intensity from the atoms. Le Bail shares the measured intensity out between reflections, and Pawley fits
one intensity per reflection; both need only the cell, space group, peak shape, background and zero. They are used to
settle those before Rietveld, to test a space group or a propagation vector, and to extract |F|² for structure
solution.

The owner decided on 2026-11-28 that each structure has a calculation method, Rietveld by default, chosen in a new
Calculation column of the Structures table. One workflow must work end to end: load a CIF with atoms, switch to Le
Bail, fit cell, peak profile, background and zero, switch back to Rietveld with every atom, ADP and moment of the CIF
still there, and continue the fit from the Le Bail cell and profile.

crysta does the computing: the method token, the extracted intensities and their file loop, the Le Bail and
Pawley fits, the fit marks, the outputs and the scale start after a switch back. This ADR decides edi's model, pages,
Python, command line and importers.

## Decision

1. **Model and files.** `edi::Structure` gains `calc_method` (crysta's token, empty for Rietveld) and
   `edi::ExperimentBase` gains `extracted_intensities` (rows of structure id, h, k, l and a `Parameter f_squared`),
   both as crysta holds them. `io.cpp` reads and writes `_structure.calc_method` in the structure file, only when it is
   not `rietveld`, and the `_extracted_intensity` loop in the experiment file, only when it has rows, by crysta's
   names and rules (ADR-0051). The adapter converts both ways. After a fit the extracted rows are copied back from
   crysta's project before the parameter states, because `copy_parameter_states` needs both walks to name the same
   parameters; each row's fit start comes with it, and rows the fit replaced are kept beside the new ones until
   the next fit or an undo (`extracted_intensities_before_fit`, never saved).
2. **The switch.** `edi::calc_method_choice(project, structure)` (`selectors.hpp`) returns crysta's offered tokens and
   its reason when only Rietveld applies. `edi::select_calc_method(project, structure, token)` runs crysta's
   `set_calc_method`. Switching to Rietveld then gives every enabled link of the structure, in an experiment with
   measured data, crysta's `rietveld_scale_start`, or leaves the scale and says so in Messages when there is none.
   The app makes the switch and its scale starts one undo step (`edi::Edit`). Atoms, ADPs, moments and their free
   flags are never changed; they stay in the structure file under every method.
3. **Structure page.** The Structures table gets a Calculation column after the Type and Structure columns: a combo
   box with crysta's options, labelled from the label registry, disabled with crysta's reason as its tooltip when only
   Rietveld applies (a link to a single crystal or a total-scattering experiment). Its kind is `text`, and it shows at
   every width (ADR-0103: only the Analysis table drops columns). For a Le Bail or Pawley structure the Atom sites,
   Atomic displacement and Magnetic moments groups are hidden and keep their content; a hidden group does no work
   (ADR-0102). The category list asks the core which groups the current structure shows. The structure view is
   unchanged.
4. **Experiment page.** In Linked structures, a Le Bail or Pawley link's Scale has its Free box disabled with crysta's
   reason (ADR-0053). Every weight fraction of an experiment holding such a link shows "—", as crysta gives none. In
   the fit results, its R Bragg, R F and magnetic R show "—" with the tooltip "No R factor: the structure's
   intensities are extracted" (ADR-0045), unless the record holds factors from an earlier Rietveld fit, which are
   shown. The structure combo box disables a Le Bail or Pawley structure on a single crystal, with crysta's reason,
   and the app's other ways to make such a link (Add, enabling a link, retargeting one) refuse with the same reason;
   Python and a file may still hold one, as crysta allows, and a structure that has such a link shows the link's
   Scale with crysta's fit mark, never a refusal of edi's own. In Reflections, a Le Bail or Pawley structure's rows show F² extracted
   (`_refln.f_squared_meas`) and, for Pawley, its s.u., in place of F calc, F² calc and |F_M⊥|²; the columns are
   declared (ADR-0105). Only a fit sets the extracted intensities, so the Text tab shows them under Everything and an
   applied text keeps them, and their own group is read-only on Info (the owner, 2026-12-29). The dictionary marks the
   category as input, since a calculation needs the rows; `category_is_output` counts it with the results. A project file
   whose rows were edited by hand opens as before. The typed text is read by itself first, so a block without rows takes
   none from it either. A space group typed in the text joins the rows it makes one reflection as one chosen on the page
   does (`rekey_extracted_intensities`: their plain mean, free when one was free, no s.u.), and Messages says so.
5. **Analysis page.** Le Bail and Pawley intensities have no rows: every row of the table is one
   parameter with one value and its slider (the owner, 2026-11-29). They show in the Experiment page's Reflections
   table, Pawley's with their s.u. The status bar's parameter count is the table's rows, free and fixed, and names the
   intensities after it ("27 in this fit (25 free, 2 fixed) + 247 intensities", "(extracted)" after a Le Bail count; the
   owner, 2026-11-29); the fit results window has an Extracted intensities row with the count and the method, and the
   reduced χ² keeps fitted Pawley intensities in its degrees of freedom, as its tooltip says. Pawley rows belonging to
   the same structure and experiment stay held when every row is held, as with FullProf `Jbt=3`. A row a
   single or joint fit adds to such rows, for a reflection that wider peaks or a moved cell bring into the range, is
   held too; a scan still adds it free. The link's Scale
   can then be fitted. If any row is free, the fit frees the remaining rows. The fit table has no action to fix all
   intensities at once. While a structure is Le Bail
   or Pawley, the table and its datablock, category and parameter selectors leave out what crysta's method rule marks
   idle: the structure's atom sites, coordinates, occupancies, displacements and moments, and an idle link Scale (the
   owner, 2026-11-28). Their values and free flags stay in the model and the file and come back on the switch to
   Rietveld. The correlation chart has no intensity rows, since crysta writes none. `Project::free_parameters` leaves
   out what crysta's method rule leaves idle, and only when some structure is Le Bail or Pawley, so a Rietveld project
   lists what it listed before. **A fit needs at least one free parameter, whatever the method** (the owner,
   2026-12-24): Le Bail and Pawley intensities follow a fit and do not count as one (`Project::anything_to_fit`). With
   nothing free the Fit button shows the wand and offers Auto fit, as for Rietveld.
6. **Fits.** `fit_policy.cpp` refuses a structure without atom sites only when it is Rietveld; exports that need atoms
   keep refusing it. Single, joint, independent and sequential fits run through crysta as before. With no free
   parameter each is refused with Rietveld's message, in the app, in Python and on the command line. An independent
   fit still takes the intensities of an experiment with nothing of its own free when another experiment has a free
   parameter (crysta's `fits_intensities`). A sequential scan's per-point intensities are crysta's `analysis/results_intensities.csv`
   and `analysis/results_intensity_counts.csv` (the row count of each experiment and structure a point records),
   which Reset and Undo set aside and put back with the other results files. Every way a dataset is shown (opening
   the project, choosing a dataset, following a running scan, a save, the report's template dataset) puts that
   point's rows on the model with its values (`scan_point_intensities`), for one experiment and for a series of
   joint fits: each group the point counts holds the point's rows by orbit, with their values and s.u., a row the
   template holds keeping its free flag and a new Pawley row free; a group counted with no rows holds none. Only a
   point `results.csv` does not record shows the template's rows. A recorded point's record goes through crysta's
   own resume check (`crysta::verify_scan_point_intensities`), so a lost file, a lost or cut group, a repeated orbit
   or a row of an unknown experiment or structure is shown as an unreadable dataset with crysta's reason, never as
   a fitted point. The point's rows are found by seeking, as a series' experiment rows are. The saved fit record and
   the text
   report count the Pawley intensity columns crysta's result reports. Parametric fits take a Le Bail structure
   once crysta's parametric fit has merged: built in this work if that happens while it is open,
   otherwise with the work that integrates the two. Pawley stays out of parametric fits.
7. **Python.** `Structure.calc_method` is a string; its setter is `select_calc_method` and raises `ValueError` with
   crysta's reason. `ExperimentBase.extracted_intensities` is a read-only list of rows with `structure_id`, `index_h`,
   `index_k`, `index_l`, `f_squared` and `f_squared_su`. diffraction-lib has neither, so each gets a necessity-register
   row (ADR-0011).
8. **Command line.** No new flag: `edi fit` reads the method from the project (ADR-0007) and saves the extracted rows
   with it.
9. **Importers and exporters.** FullProf (ADR-0096): a phase with `Jbt=2` imports as Le Bail, with its atoms when it
   gives any. Its `Irf=2` intensity file is listed as an import gap. For a constant-wavelength neutron pattern
   with `Ilo=0`, `Jbt=3` and `Irf=2` import as a Pawley phase with all intensities held. The importer divides
   the file's integrated intensities by the listed multiplicity and the Lorentz factor at the starting cell
   to recover each orbit's squared structure factor. `Jbt=-2` and `Jbt=-3` stay refused.
   Export writes `Jbt=2` and `Irf=0` for a Le Bail structure, with its atoms, which FullProf uses to start its
   first run. Pawley export is unsupported. A magnetic Le Bail structure is written as
   `Jbt=2`, `Isy=0` and `Irf=1` in its magnetic cell, under its family space group and without atoms, with its
   reflections in `project<n>_<pattern>.hkl`, the name FullProf reads in the multi-pattern format: FullProf's profile
   matching generates reflections from an ordinary space group, which drops the magnetic reflections that group
   forbids (`(0 0 1)` of the Co2SiO4 example in Pnma.1), while a reflection file is read as given (FullProf manual,
   `Irf=1` and the `CODFILn.hkl` format). Each file lists the reflections crysta calculates for the structure in that
   bank, one per Laue orbit with the orbit's multiplicity, so FullProf fits one total intensity per orbit, as crysta
   does. Moments have no place in a `Jbt=2` phase, and atoms alone would start the magnetic reflections at zero, so
   FullProf starts every intensity alike. The magnetic group follows the space group as comment lines, which FullProf
   skips, because the family group alone cannot say which reflections the magnetic one adds. Import reads such a
   phase (`Jbt=2`, `Irf=1`, with one pattern as `<code><n>.hkl` or `hkl<n>.hkl`, with several as
   `<code><n>_<pattern>.hkl`) back as a magnetic Le Bail structure under that group, without atoms, and checks that
   the reflections and multiplicities crysta generates for it in each pattern are the listed ones. A missing or
   malformed list, a list for some patterns only, atoms beside a list, an `Irf=1` list without the group lines (one
   another program wrote) and an edited list are refused with the reason, since EDI generates reflections from
   symmetry and cannot keep an arbitrary list. After a FullProf run the `.new` file has dropped the comment lines and
   set `Irf=2`; it imports as any `Irf=2` phase does, under its space group, so its magnetic-only reflections are not
   kept. A relation between parameters a Le Bail fit leaves idle is not exported.
   cryspy (ADR-0099) refuses a Le Bail or Pawley structure as well as one without atoms, since it has neither mode.
   GSAS-II's `LeBail` and `doPawley` stay refused (ADR-0097).
10. **Labels** (ADR-0104). `structure.calc_method` "Calculation", short "Calc."; `structure.calc_method=rietveld`
    "Rietveld", `=le_bail` "Le Bail", `=pawley` "Pawley"; `extracted_intensity` "Extracted intensities";
    `refln.f_squared_meas` "F² extracted"; `refln.f_squared_meas_su` "s.u.".
11. **Tests.** Core: the owner's workflow on an example project (atom categories identical after Le Bail and back,
    the scale start), undo of a switch, save and reopen under Le Bail, the fit write-back of rows, the fit marks, a
    structure without atoms under Le Bail, the single-crystal refusal, a FullProf `Jbt=2` import and export. Python and
    the command line on the same project. QML: the column, its disabled reason, the hidden groups and the Pawley row.
    The numerical references are crysta's. Two example projects, runnable with `edi fit`:
    `pd-neut-cwl_lbco-hrpt_le-bail` (Le Bail on LBCO HRPT, the owner's workflow from a structure with atoms) and
    `pd-xray-cwl_pbso4-lab_pawley` (Pawley on the PbSO4 lab X-ray pattern).
    Since 2026-12-16 the app's Le Bail example is the CeO₂ standard (`pd-xray-cwl_ceo2-round-robin`), which has its
    own data, and its Pawley example is sucrose (`pd-xray-cwl_sucrose-11bm`) (owner). The LBCO and PbSO4 projects left
    the list and stay test projects with their pinned results.
    Since 2026-12-24 that example also holds the round robin's sample, fitted by Rietveld on its own, and the standard's
    extracted intensities, so that its pattern opens close to the data.

## Consequences

- A user can settle the cell and profile with Le Bail and return to Rietveld without losing the structure.
- Magnetic form factors and scattering lengths stay visible under Le Bail, unused by it.
- Undo of a fit restores the extracted intensities with the parameters: a fitted row from its start, and rows the fit
  replaced from the rows held before it, kept in memory. Fit starts and correlations in the analysis file hold no
  intensities, so undoing the fit of a reopened project restores the parameters but not the intensities.
- This needs a crysta SDK with the Le Bail and Pawley fits.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| The method on the Linked structures row | Overruled by the owner: it lives on the structure. |
| One switch for the whole project | Rejected: a Rietveld phase beside a Le Bail one needs a method per structure. |
| Clear the atoms when leaving Rietveld | Rejected by the owner: switching back restores every atom. |
| One Analysis row per intensity | Rejected by the owner: hundreds of rows. |
| One Analysis row per structure and experiment, "Pawley intensities (N)", with one Free box | Replaced by the owner (2026-11-29): a row without one value breaks the slider, and the intensities are always fitted. |
| A Reset intensities action | Deferred: switching to Rietveld and back starts them again, and undo brings them back. |
| The label "Fitting method" | Rejected: "Fitting methods" already names least squares, maximum likelihood and MCMC on the Features page. |
