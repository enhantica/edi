# 0126. Loading measured data: essential values and automatic options

- **Status:** Accepted
- **Date:** 2026-11-30
- **Implementation:** ✅ Implemented — the popup on every load route, the essential values, the three steps, their
  Settings switch, the Excluded regions group's Estimate, Python's `excluded_regions.auto_detect()` and the
  documentation page; the direct-beam detector is crysta's
- **Priority:** High
- **Forward constraint (binding on new features):** a new way to load measured data, or a new value a file can carry,
  goes through this ADR's one popup and one list of essential values: the popup is shown after the route's reads
  (ADR-0110) and before its apply, a value the file supplies is never asked, and every automatic step applies inside
  the load's one undo step through `edi::apply_load_options`, never beside it.

## Context

A user who loads measured data into a new experiment gets a calculation far from the data: the wavelength is the
1 Å start value no instrument supplies (`simulation_experiment`), the direct beam at the lowest angles of a
constant-wavelength powder pattern sits in the fit, the background has no points, and only the phase scales were
brought to the data's level, always and silently (ADR-0094). Each automatic step already had a design of its own: the
common scale factor on load (ADR-0094), the engine's background estimate with its `_background_estimate.mode auto`
(ADR-0040, whose alternatives rejected an estimate on load because it hid a modelling choice), the excluded regions
with their table and chart tint (ADR-0044), and the load routes reading off the GUI thread and settling once
(ADR-0110). The owner asked for one popup on loading measured data that asks only what edi cannot know from the file
and offers the automatic steps as check boxes (2026-11-30), and then that every step is offered on every load as a plain checked box, since the regions, the
background and the scale belong to the loaded data, in the order regions, background, scale.

## Decision

1. **One list of essential values per experiment type, in the core.** `edi::essential_values` (`core/include/edi/
   data_load.hpp`) lists, for an experiment, the values its type needs that a measured-data file cannot supply, each
   with whether it is known. **One definition of supplied, carried with the value:** a value is known when somebody
   set it, and nothing else. A new experiment marks the wavelength and the d-to-TOF conversion `simulation_experiment`
   writes as placeholders (`Parameter::placeholder`, kept by copies); every write clears the mark, whatever the
   number: the Main tab's editor (confirming the shown value is a write there too), the popup's answer, Python's
   `value`, the FullProf header and `.int` readers. The project file carries the mark as CIF's unknown, `?`: a
   placeholder is written as `_instrument.setup_wavelength ?` and read back as the start value, still unsupplied, so
   Save and Open keep an untouched start unknown and a supplied 1 Å known; a file from elsewhere that declares a
   number has supplied it. The spelling belongs to the format, not to a second writer: the placeholder crosses to
   crysta as the item it declares unknown (`unknown_items`), crysta's writer puts the `?` in the
   staged, validated document every save path shares (the project folder, the Text tab, an archive), and crysta's
   loader reads it as edi's parser does; nothing rewrites a published file. The popup, the editor, the file and the final apply read the same mark. The table, over
   every type crysta computes (`supported_experiment_types`):

   | type | essential value | why the file cannot supply it |
   |---|---|---|
   | powder, constant wavelength, neutron | `instrument.setup_wavelength` | a plain `x y [σ]` file names no wavelength |
   | powder, constant wavelength, X-ray | `instrument.setup_wavelength`, `setup_wavelength_2`, `setup_wavelength_2_to_1_ratio` | a plain file names no tube; the second line and its ratio are optional, left empty for a single line |
   | single crystal, constant wavelength, neutron | `instrument.setup_wavelength` | a reflection file holds h k l F² σ, no wavelength |
   | powder, time of flight, neutron or X-ray | `instrument.calib_d_to_tof_offset`, `calib_d_to_tof_linear` (DIFC), `calib_d_to_tof_quadratic` (DIFA) | a TOF file holds times, not the bank's conversion, which an instrument file states as these three |

   A type's values are a set from one source (a tube, a bank's calibration): the first of the X-ray set and DIFC of
   the TOF set are the ones no calculation can do without, and the others are asked with them and known with them
   (`EssentialValue::known`), so an experiment that knows its wavelength is never asked for a second line it does not
   use; each value also says whether the experiment holds a number to prefill (`present`) and whether it may stay
   empty (`optional`).
   | single crystal, time of flight, neutron | none | each reflection carries its wavelength |

   The radiation probe and the sample form are the experiment's type, chosen at Create experiment or taken from an
   online entry before the file is read, so they are never asked here. The same list serves the assistant's
   essential-fact question cards (ADR-0058). A load the assistant starts opens no popup: a value the file does not
   give refuses that load, the refusal names the value, and the assistant asks for it or sets it before loading
   again (the owner, 2026-12-17).

   Create experiment shows the same values as fields under its instrument file, with their start values, checked by the
   same rules: Create is off while one is refused. A typed value is written as supplied. A start value left as it is
   stays unsupplied without data, so a later load asks for it.

2. **One popup after the reads, before the apply.** Measurement swaps in a measured experiment are left to a later change.
   Every route that first loads measured data into an experiment
   (a file, from the web, several files as separate experiments or a scan, and a data file for a new experiment)
   runs its reads in its background job as before (ADR-0110), then stops: the project
   publishes `dataLoadQuestion` and waits with its reads (`ProjectViewModel::finishDataLoad`). The popup
   (`DataLoadOptionsDialog`, built from the app's dialog, check box and text field components as the datasets choice
   dialog is) shows first, with no heading, the essential values the experiments still lack in one row of the sidebar's
   own value fields (title above, unit inside on the right, the boxes sharing the row equally from the check boxes' left
   edge: one for constant-wavelength neutron data, three for X-ray, three for time of flight; the owner, 2026-12-03),
   prefilled with the experiment's current value (selected, so typing replaces it) and
   checked against every lacking experiment as the Main tab checks a typed value (`essentialDraftRefusals` through
   `LoadOptionCheck`: the range, and a wavelength the calculation cannot hold, ADR-0010; the starting values once, and
   after an edit only the patterns whose answers changed), then three check boxes,
   each with at most two grey lines, aligned with its label's text, saying what it does and that it is removed,
   estimated again or adjusted in its sidebar group:
   - **Automatic excluded regions**: the regions the detector finds in each pattern (each bank of a file has its own), added as found: the popup shows no
     data, so it shows no start and end fields either (the owner, 2026-12-03); checked, the step's result for the new
     data stands in place of the experiment's regions, so with none found the new data starts without excluded
     regions, which the line says. The sidebar's Excluded regions group has the same detector behind an **Estimate**
     button beside Add region (as Linked structures has one beside Add linked structure): it adds the region
     found, as one undo step, or says why none was added.
   - **Automatic background**: one estimate (ADR-0040) from the data outside the excluded regions, written as plain
     points or terms. Like the regions it belongs to the loaded data, and it leaves the estimation mode as it was: a
     new experiment stays manual, and a project saved with `_background_estimate.mode auto` keeps it (the owner,
     2026-12-10).
   - **Automatic scale**: the common phase-scale factor (ADR-0094), without the starting background point the
     standalone factor adds.
   Every box is a plain check box, checked on every load (the owner, 2026-11-30): the three belong to the loaded data, so a checked step computes its result for the new data in
   place of whatever the experiment held for earlier data, and an unchecked step writes nothing. **Unchecked
   background on an experiment that already estimates its background:** its points or terms stay and are recorded
   as the estimate's for the new data and settings (`retain_background_estimate`, as fitted points are recorded
   after a fit), so the next calculation neither refuses nor estimates again; the next change of data or settings
   estimates as before. **Checked background always estimates for the loaded data**, whatever the record says
   (`invalidate_background_estimate` first), so points declined at one load are never reused by the next; the
   refresh runs on a probe where every other experiment's record is current, so no sibling is estimated or refused
   along. An answer to an essential value reaches only the experiments that lack it, so a batch mixing a
   header-bearing reflection file with an uncalibrated one keeps the header's wavelength; once the load is in,
   every essential value must be known, or the load is refused, whoever answered.
   OK applies the load with the choices (`applyDataLoad`); Cancel, Escape or closing the popup drops the load's reads
   and changes nothing (`cancelDataLoad`), settling the load as not loaded and removing a copied scan's folder. A
   load that asks nothing — every essential value known — applies the defaults silently when the Settings switch
   **Loading measured data: Apply the defaults** (Preferences, Projects; `Preferences.askDataLoadOptions`, on by
   default) is off; a missing essential value is asked whatever the switch says. A route that applies in the same
   call — the assistant's admitted input, a non-local file — applies the defaults without asking: the assistant asks
   essential values beforehand through its own question cards (ADR-0058), and its admitted file is one the user
   already confirmed. A project set-up loads its data without the estimate and without the scale: it writes its own
   scale and the background points it names, or else estimates once, after all its other values and from the
   measured pattern alone, so its points do not depend on whether a calculation is through. When that estimate is
   refused, the background stays empty and the set-up's scale stays. It makes one experiment, so a file with several
   detector banks or datasets is refused before anything is written. A set-up
   excludes exactly the regions it names, none when it names none, and its answer lists the detected regions left in.
   All this holds whether its actions are shown or not.

3. **One transaction, one order, off the GUI thread.** Every route (Load data from a file, from the web,
   several files as separate experiments or a scan, a data file for a new experiment, a series of
   joint fits) runs the same path: its first phase builds a `LoadPlan`, the project as the load leaves it on a
   detached copy with the loaded experiments installed (`produced`), and hands it to a second background job that
   applies `edi::apply_load_options` to each produced experiment in this order: the essential values, the excluded
   regions, the background, the scale, so each step uses the one before (the background is estimated without the
   excluded points, the scale after the background). Only then does the GUI thread publish, as one edit on the live
   project, the prepared experiments: `Edit::load_data` into the target, `add_experiments` for new ones,
   `replace_project` for a scan or a series. A new series requires a template experiment without observations.
   Nothing is installed until the publication, so a refused option (an
   essential value the Main tab would refuse, a region that ends before it starts, an estimate the engine refuses
   only says so) leaves the project and its history untouched; a project that moved between the plan and the
   publication (`revision`), or was saved to another folder meanwhile (`path`), refuses too, and the user loads
   again. The copied folder of a scan or series has one owner from the read to the publication: the pending load,
   which removes it when the load is dropped, refused, or still pending when the project closes. The scale step is ADR-0094's `apply_common_scale`
   without its starting point, the background step ADR-0040's mode and refresh on a copy, so no other experiment's
   due estimate rides along; neither has a second path here. The detector's defaults, the preview the popup asks
   about and the background and scale calculations all run in the two jobs, never on the GUI thread (ADR-0110).

4. **The region detector.** crysta's `detect_direct_beam_regions`, reached through the adapter
   (`edi::direct_beam_regions`) and `edi::detect_excluded_regions`, which the popup, the sidebar's Estimate and
   Python's `excluded_regions.auto_detect()` share; the core decides when it applies (a powder with measured data,
   never single-crystal data). A time-of-flight pattern gives its unreliable ends (the owner, 2026-12-03): from either
   end, the run of points whose point-to-point scatter exceeds a third of the local level
   (NaCaAlF on WISH, bank 1: 4858 to 6065 µs and 239 208 to 256 933 µs, where the example excludes 0 to 7000 and
   240 000 to 300 000 by hand). Single-crystal data offer the scale step only: the popup shows neither the regions nor
   the background step and the load runs neither (the owner, 2026-12-03). For a constant-wavelength powder: The pattern must begin inside the beam (its first point far above
   its level and near the crest), its tail falls to a trough, and a broad shoulder rising right after the trough and
   levelling off belongs to the beam's halo, as the hand-excluded references cover it; a rise that falls back is a
   sample peak and ends the region at the trough, and a tail still falling when a fifth of the pattern is used up
   gives nothing; every end is confirmed by the points after it. Co₂SiO₄ on D20 (the
   `pd-neut-cwl_cosio-d20_2k` project), replayed on its data: the first point 4086 counts at 0.10°, the crest 4283 at
   0.20°, the trough 236 at 3.30°, the shoulder's climb (counted by its height, not its steps) to its last maximum at
   5.30°, confirmed by the 20 points after 5.40° (level 325, counting noise 18), so the region 0 to 5.40° is proposed,
   inside the independent 5.30° to 6.10°; FullProf's reference project excluded 0 to 6°. Other excluded regions (sample-environment peaks, detector gaps) are not detected; the
   detector's result type takes them later.

   **Points that were not measured** (zero counts and a zero uncertainty at the ends of a padded file, any point with a
   zero uncertainty inside the pattern) form regions too, for every powder: one for each run of neighbouring points, from
   its first point to its last, with the reason *not measured*. A run of one point starts and ends at it. A point counts as
   not measured when its uncertainty is exactly zero in a pattern that has some positive uncertainty, whatever its counts.
   A point with a nonzero uncertainty is never excluded for this reason; a reader of measured files stores one that is
   practically zero as zero (below).

   These points are not a choice and not rows of the project. `excluded_region` holds the user's regions only. One function,
   `point_exclusions`, says for each row of the data whether it is out and why: it lies in a region of the user's, or it was
   not measured. The fit, the background estimate, the calculated values and their status, the charts, the report, the scan
   views and every export ask it. The ranges of unmeasured points are made from its answer only to be listed or drawn. So:

   - Of two rows at one x, the measured one stays in the fit and the other is left out. No range holds that x, since it
     would take both. A plain or NeXus file, which keeps one row for each x, keeps the measured one.
   - An unmeasured point needs no d-spacing. A time-of-flight file can be padded from before the calibration's offset: the
     calibration is checked over the measured points, when a project or a file is read, when the popup's answers are taken
     and for each file of a scan. A measured point there is refused. In a NeXus file on a Q axis an unmeasured
     channel at Q = 0 becomes the angle 0.

   - The popup's box covers only the direct beam and the noisy ends. The unmeasured points are left out whether or not it is
     checked, and the note under the box says so. Messages names them, also those that a stored region
     covers, apart from what the box did to the stored regions. This holds for a NeXus axis in Q or d too, once the
     answers convert it.
   - The sidebar's Excluded regions group holds the user's regions only. Measured range counts the points that were not
     measured, and in its table of points the struck-out eye says why a point is out: *Not measured*, *In an excluded
     region*, or *Outside 0° to 180°* once the 2θ offset is applied. With more than one reason it says *Not measured*
     first, then *Outside*. The report's table of excluded regions lists their places.
   - Up to five runs are named one by one. A pattern with low counts can have hundreds of empty bins, so above five one line
     stands for them all: how many points in how many places, from the first to the last. `unmeasured_lines` decides this
     for Messages and the report. In Python `experiment.unmeasured_regions` always gives every run.
   - A view judges each point by its own row, never by where it falls on the axis shown, and shades a region only over points
     that have a place there: on d, Q or sinθ/λ a run without d-spacings is not shaded. A point without
     a place there sets no colour and no height either.
   - With only the included range shown, a line breaks where an excluded range lies between two fitted points, whether or
     not a point was measured in it. The break takes no fitted point away. A run of up to three unmeasured points, as empty
     bins between low counts, is no gap (`line_gaps`): the measured line and the calculated curves run on past it, and it
     does not divide a peak in the misfit summary.
     With only the included range shown, a hover in the Map or Stacked view still tells no intensity there.
   - A series row that merges several experiments asks each point's own experiment. A range is excluded there where one of
     them leaves it out and none has neighbouring fitted points of its own on both sides of it. This is decided on the
     whole pattern, before it is thinned for the view, so the rows are read again after a region is edited.
   - A saved project does not list them. Its data keep the zeros they come from, and `_data.calc_status` marks them `excl`.
   - Data that replace others bring their own unmeasured points, and the user's regions stay.
   - A stored region equal to an unmeasured run is the user's. A file does not tell one somebody drew from one an earlier
     build stored, so it stays, can be edited and removed, and still applies when other data measure that point.
   - Each file of a scan or of a series of joint fits is judged by its own points, together with the user's regions.

   **Only an uncertainty the file gives can be zero for this reason.** One rule reads it for every format
   (`crysta::judge_uncertainties`). The column is judged first, then single points:

   | uncertainty in the file | what the load makes of it |
   |---|---|
   | the same in every row | not a measured one: √y for the whole column, with a message |
   | zero or tiny in every row, or a mix | the same |
   | zero or tiny at single points beside usable ones | not measured: kept with a zero, out of the fit; the message gives their number |
   | intensity and uncertainty 0 (an empty bin) | the same; among few counts the message advises wider bins |
   | small, but not tiny | kept |
   | negative | √y, and the message gives their number |

   "The same in every row" is not said of fewer than ten rows, nor of intensities so equal that measured uncertainties
   would be equal too. "Tiny" is a σ/√y below 1/100 000 of its median over the file, and a column is tiny when the median
   of σ/y is below 1e-9. Both medians leave out the points below a millionth of the highest intensity: the tails of a
   calculated pattern without background would set them. √y at an intensity of zero is that of the smallest positive
   intensity, or 1 for whole counts.
   crysta's ADR on plain data files has the reasons. An uncertainty derived from the counts (two columns, GSAS `STD` and
   `FXY`, a diffractometer file, a NeXus file without errors) is never judged: a bin with no counts was measured, and is
   left out as a nonpositive intensity where the reader leaves those out. The uncertainties in a project file
   meet the rule when it is opened, with the same message, except that equal positive values stay as written: a
   project may weigh its points alike, and the reader that wrote the file has judged its data already. A written zero is
   not told again.

   **Reflections of a single crystal keep the uncertainties their file gives**, and the fit weighs them so (the owner,
   2026-12-24). When these are the same for every reflection, or practically zero for some or all of them, by the limits
   above, the load says so and changes nothing.

   **One message for a file** says what was done with its uncertainties, in crysta's words for every format: in the app
   after the load, for the first file of a scan too, and in Python as a warning. Opening a project does not repeat how
   many points were left out. The experiment shows it: *Not measured* beside the number of points in the app,
   `unmeasured_points` in Python, and the first line of a fit on both command lines. This number counts the empty bins (no
   counts, no uncertainty) too, and says so; the message of the load leaves them out, by the table above. A fit of a scan
   judges each file by itself; a warning names the file it starts from and holds for the files after it until the next
   one.

5. **Python and the CLI.** The essential values and the detector are callable from Python
   (`experiment.excluded_regions.auto_detect()`, mirroring `background.auto_estimate`); the project file needs no new
   field: the three steps write ordinary excluded regions (those of measured points), `_background_estimate.mode` and phase scales, so the CLI
   and Python reach the same state as the popup. Where no popup asks (a project's file and its linked data,
   `ExperimentFactory.from_data_path`, a TOPAS, FullProf or GSAS import, the assistant) nothing is added: the points that were
   not measured follow from the data. An export to another program leaves these points out of its data file and writes the
   user's regions only. A region for each run is no general way: FullProf 8.50 stops above 30 regions in a pattern and
   refines no background point that lies in one, the Jana2020 export writes no regions, and the MAUD export none
   beside a zero shift. An unmeasured point inside a region of the user's is written with it, with an uncertainty of 1,
   unless it has no d-spacing (a time of flight at or before the calibration's offset, an angle of 0).

6. **Messages.** Each step says what it did: the value set with its unit, the region added or what it replaced, with
   its reason (the direct beam, a noisy end), the regions removed when the new data ask for none, the points that were not
   measured, the background estimated (with why the calculated peaks were used or not, as ADR-0040 §7), and the scale's own notes
   (ADR-0094 §2 and §3).

## Consequences

- The first calculation after a load is close to the data without hand work, and every automatic change is visible.
  A first load can be undone; a load that replaces measured data asks first and cannot be undone (ADR-0149).
- ADR-0094 §1's unconditional scale on load becomes the default of a checked box; the behaviour with the box checked
  is unchanged. ADR-0040's rejected alternative "estimate on load" is answered: the estimate is a visible choice.
- A load now waits for the user between its reads and its apply. `wait_for_load` keeps its contract (the data is
  in); a caller that needs the data without a user answers the popup: `wait_for_load_answered` (the defaults, any
  key overridden) in the app's own tests, `applyDataLoadDefaults` in the demo's reflection loads; a walkthrough that
  shows the popup uses `wait_for_load_question` and answers it in its next step (`fill:` the wavelength, `choose:OK`).
- A load reads the files in one job and prepares the options in a second; between them the popup, with the target's
  removal still watched; a drop or Cancel at any point removes a copied scan's folder.
- An untouched start value is saved as unknown (`?`), so the next data load asks for it.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Let the box also decide about the points that were not measured | Rejected: unchecked, it left points without a weight in the project, where the background estimate read them and the fit refused them. |
| Store a region for each run of unmeasured points, and drop those with the same bounds when the data change | Rejected: a region the user drew with those bounds was dropped with them, and removing a stored row left the calculated output out of step with the fit. |
| Leave those points to the regions alone | Rejected: removing a region, or a scan's file with another dead channel, brought them back with an invented weight. |
| Ask the essential values on the Main tab after the load, as before | Rejected: the first calculation then runs with the 1 Å start value, and the user has to know to look. |
| Checkboxes checked only when the experiment holds nothing yet | Rejected by the owner (2026-11-30): on a fresh load nothing exists yet, and the regions, background and scale belong to the data being loaded, so every load offers all three. |
| A box that names what it replaces ("Replace the 2 excluded regions with the detected ones") | Rejected by the owner (2026-11-30): the regions, background and scale belong to the loaded data, so a checked step simply computes them for the new data; the explanation line says that. |
| A "do not show again" box in the popup | Deferred: the Settings switch covers it; a box in the popup could hide the essential values it still has to ask. |
| Detect the direct beam from the instrument name | Rejected: a plain file names no instrument, and the edge is in the data. |
| Apply the steps after the load as separate edits | Rejected: three more undo steps, and a Cancel after the load would leave the data in. |
