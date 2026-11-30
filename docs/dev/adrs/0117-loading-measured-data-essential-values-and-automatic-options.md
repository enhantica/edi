# 0117. Loading measured data: essential values and automatic options

- **Status:** Proposed
- **Date:** 2026-11-30
- **Implementation:** 🟡 Partially implemented — the popup on every load route, the essential values, the three steps
  and their Settings switch are in the app; the direct-beam detector runs in edi's core until crysta carries it; the
  Python surface and the documentation follow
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
background and the scale belong to the loaded data, in the order regions, background, scale (relay records
`ed358cdf1` and `c0a313266`).

## Decision

1. **One list of essential values per experiment type, in the core.** `edi::essential_values` (`core/include/edi/
   data_load.hpp`) lists, for an experiment, the values its type needs that a measured-data file cannot supply, each
   with whether it is known. A value is known when the user, a file or a project set it: positive, finite and not the
   start value a new experiment is built with (`kStartWavelength` 1 Å, `kStartDtofLinear` 7000 µs/Å, the constants
   `simulation_experiment` writes). The table, over every type crysta computes (`supported_experiment_types`):

   | type | essential value | why the file cannot supply it |
   |---|---|---|
   | powder, constant wavelength, neutron or X-ray | `instrument.setup_wavelength` | a plain `x y [σ]` file names no wavelength; the X-ray second wavelength is optional and stays on the Main tab |
   | single crystal, constant wavelength, neutron | `instrument.setup_wavelength` | a reflection file holds h k l F² σ, no wavelength |
   | powder, time of flight, neutron or X-ray | `instrument.calib_d_to_tof_linear` (DIFC) | a TOF file holds times, not the bank's conversion; the offset and quadratic terms are 0 for many banks and stay on the Main tab |
   | single crystal, time of flight, neutron | none | each reflection carries its wavelength |

   The radiation probe and the sample form are the experiment's type, chosen at Create experiment or taken from an
   online entry before the file is read, so they are never asked here. The same list serves the assistant's
   essential-fact question cards (ADR-0058).

2. **One popup after the reads, before the apply.** Every route that loads measured data into an experiment (Load
   data from a file, from the web, several files as separate experiments or a scan, Replace measured data, and a
   data file for a new experiment) runs its reads in its background job as before (ADR-0110), then stops: the project
   publishes `dataLoadQuestion` and waits with its reads (`ProjectViewModel::finishDataLoad`). The popup
   (`DataLoadOptionsDialog`, built from the app's dialog, check box and text field components as the datasets choice
   dialog is) shows the essential values the experiments still lack, prefilled with their current values and checked
   as the Main tab checks a typed value (`essentialValueRefusal`: the range, and a wavelength the calculation cannot
   hold, ADR-0010), then three check boxes, each with one line saying what it does:
   - **Automatic excluded regions**: the regions the detector proposes, listed as start and end fields with Remove;
     off and saying so when it found none.
   - **Automatic background**: `_background_estimate.mode auto` and one estimate (ADR-0040), from the data outside
     the excluded regions.
   - **Automatic scale**: the common phase-scale factor (ADR-0094).
   Every box is a plain check box, checked on every load (the owner, 2026-11-30, relay record `c0a313266`): the three
   belong to the loaded data, so a checked step computes its result for the new data in place of whatever the
   experiment held for earlier data (its excluded regions, its background points or terms, its phase scales), and an
   unchecked step leaves the experiment as it is. The one-line explanations say so; there is no replace or keep wording.
   OK applies the load with the choices (`applyDataLoad`); Cancel, Escape or closing the popup drops the load's reads
   and changes nothing (`cancelDataLoad`), settling the load as not loaded. A load that asks nothing — every essential
   value known — applies the defaults silently when the Settings switch **Loading measured data: Apply the defaults**
   (Preferences, Projects; `Preferences.askDataLoadOptions`, on by default) is off; a missing essential value is asked
   whatever the switch says. A route that applies in the same call (the assistant's admitted input, a scan project's
   synchronous paths) applies the defaults.

3. **One undo step, in one order.** `edi::apply_load_options` applies the choices to the loaded experiment in this
   order: the essential values, the excluded regions, the background, the scale, so each step uses the one before
   (the background is estimated without the excluded points, the scale after the background). It runs inside the
   load's own edit — `Edit::loaded` wraps `Edit::load_data` as `Edit::rescaled` did, `applyLoadOptions` runs on the
   replacement project before `replace_project`, and `Edit::added_with_options` wraps `add_experiments` — so Undo restores
   the experiment, or removes the new ones, as before the load. The scale step is ADR-0094's `apply_common_scale`,
   the background step ADR-0040's mode and refresh; neither has a second path here. An essential value the Main tab
   would refuse refuses the whole load, with nothing written; an estimate the engine refuses leaves the background as
   it was and says so in Messages.

4. **The direct-beam detector.** `edi::detect_direct_beam` finds, for a constant-wavelength powder pattern only, the
   direct beam's edge at the lowest angles: the beam's crest among the first points (a scan may start just before the
   beam's centre, so the highest of the points within a degree of the start), standing far above the pattern's level
   (its 10th percentile, the baseline ADR-0094 uses), then the tail falling point by point, on a three-point running
   median, until three points bring no new minimum; the region runs from the pattern's start to that minimum. It
   refuses rather than guesses: a pattern starting above 5° 2θ, a crest less than five noise widths or twice the
   baseline above it, a descent of fewer than three points, a rise of more than three noise widths inside it, or a
   minimum that does not reach the level (the baseline plus three noise widths) and half the crest, give no region.
   Co₂SiO₄ on D20 (the `pd-neut-cwl_cosio-d20_2k` project) is the reference case, replayed on its data: the crest is
   4283 counts at 0.20°, the tail reaches 236 at 3.30° (the baseline is 325, the noise 8.8), and the region 0 to 3.30°
   is proposed; FullProf's reference project excluded 0 to 6°, which also covers the sample's background rise after
   the tail. The algorithm belongs beside
   crysta's background estimate (`crysta::background_estimate.hpp`) as a crysta unit edi's core wraps; it runs in
   edi's core until that unit lands. Never for time-of-flight or single-crystal data. Other excluded regions
   (sample-environment peaks, detector gaps) are not detected; the detector's result type takes them later.

5. **Python and the CLI.** The essential values and the detector are callable from Python
   (`experiment.excluded_regions.auto_detect()`, mirroring `background.auto_estimate`); the project file needs no new
   field: the three steps write ordinary excluded regions, `_background_estimate.mode` and phase scales, so the CLI
   and Python reach the same state as the popup.

6. **Messages.** Each step says what it did: the value set with its unit, the region added or what it replaced, the
   background estimated (with why the calculated peaks were used or not, as ADR-0040 §7), and the scale's own notes
   (ADR-0094 §2 and §3).

## Consequences

- The first calculation after a load is close to the data without hand work, and every automatic change is visible
  and undoable with the load.
- ADR-0094 §1's unconditional scale on load becomes the default of a checked box; the behaviour with the box checked
  is unchanged. ADR-0040's rejected alternative "estimate on load" is answered: the estimate is a visible choice.
- A load now waits for the user between its reads and its apply; callers that need the data (the documentation
  capture, tests) see the question through `dataLoadQuestion` and answer it as a user would (`wait_for_load` returns
  when the popup asks).
- A background chosen in the popup is estimated on the GUI thread when the load applies (the job estimates only an
  experiment already in auto mode, ADR-0110 §5); moving that estimate into the job is a follow-up.
- An experiment whose wavelength is exactly the 1 Å start value is asked again at every data load, including one a
  user set to 1 Å by hand; typing the value once more answers it.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Ask the essential values on the Main tab after the load, as before | Rejected: the first calculation then runs with the 1 Å start value, and the user has to know to look. |
| Checkboxes checked only when the experiment holds nothing yet (the packet's first defaults) | Rejected by the owner (2026-11-30, `ed358cdf1`): on a fresh load nothing exists yet, and the regions, background and scale belong to the data being loaded, so every load offers all three. |
| A box that names what it replaces ("Replace the 2 excluded regions with the detected ones") | Rejected by the owner (2026-11-30, `c0a313266`): the regions, background and scale belong to the loaded data, so a checked step simply computes them for the new data; the explanation line says that. |
| A "do not show again" box in the popup | Deferred: the Settings switch covers it; a box in the popup could hide the essential values it still has to ask. |
| Detect the direct beam from the instrument name | Rejected: a plain file names no instrument, and the edge is in the data. |
| Apply the steps after the load as separate edits | Rejected: three more undo steps, and a Cancel after the load would leave the data in. |
