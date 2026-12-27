# :ed-experiment: Experiment

An experiment describes an observation of the sample or a simulation of that observation. It combines measured data or a calculation range with an instrument model, peak profile, background and links to the contributing structures.

## Identify the measurement

Choose the sample form, radiation probe and beam mode that match the experiment. Constant-wavelength powder data use scattering angle; time-of-flight data use the calibrated time axis. Single-crystal observations describe reflections rather than a continuous powder profile.

The [glossary](../glossary.md) explains the experiment labels. The [lessons](../tutorials/index.md) start from checked example projects: use one that matches your measurement as a starting model, within its stated scope.

## Observations or a simulation range

Measured observations supply the intensities and uncertainties used by a fit. A simulation supplies the range over which the current model is calculated, without requiring measured intensities.

A saved experiment declares one of these forms. A complete project can contain both simulation and measured-data experiments; fitting uses the experiments with observations.

For powder text input, verify the independent variable, its units, intensity and optional uncertainty column. Check the imported range and any import diagnostics. See [data formats](../data-formats.md) before preparing a file.

## Instrument and peak profile

[Instrument settings](../../physics/calibration.md) describe the measurement geometry and calibration, such as wavelength or the relationship between time of flight and diffraction spacing. The [peak profile](../../physics/profiles/index.md) describes reflection shapes and broadening.

Check peak positions and widths before changing structural parameters to compensate for disagreement. A profile appropriate to one instrument or measurement need not describe another.

A peak's width comes from the instrument and from the sample, and the peak profile keeps the two apart: the
instrument's widths (U, V, W, X, Y and Z, or their time-of-flight counterparts) and the sample's size and strain terms.
The instrument's part can come from a file another program wrote: FullProf's `.irf`, a GSAS `.prm` or `.iparm`, a GSAS-II
`.instprm`, a MAUD `.par` or `.mdb`, or a CIF with an instrument block. It can also come from Edi's own `.edi`: an instrument file
you saved, or the file of a powder experiment in another project. **Load ▾** in the **Instrument file** cell has a
line for each. A loaded file's values are
ordinary parameters that stay fixed in a fit unless you free them. An instrument fitted on a standard can be exported as an `.irf`,
`.instprm` or `.edi` file and loaded for a sample measured on the same instrument, so a fit of the sample changes only its own
terms. An instrument taken from an experiment with combined peak widths, loaded or saved, may include that sample's
broadening, which makes the size and strain broadening fitted with it too small.
[Lesson 3.15](../../application/tutorials/lessons/3.15.md) goes through it.

## Background and excluded regions

The [background](../../physics/background.md) accounts for the contribution beneath the diffraction peaks. Select a representation appropriate to the measurement and inspect its behaviour between and under peaks. An automatic estimate is a starting model that still needs inspection.

Excluded intervals remove observations from the fitting objective. Record why a region is excluded; an exclusion changes the evidence used to assess the model and its agreement factors.

## Contributing structures and scales

Link each contributing structure and review its scale. One experiment can sum contributions from several phases. Several experiments can observe the same structure under different measurement conditions.

Scales connect phase contributions to the experiment. Interpret any derived composition or phase fraction in the context of the model and its conventions.

## An experiment file

An experiment is saved as one `.edi` data block. The example below is `experiments/cu_ka.edi` from the LiF project — a constant-wavelength X-ray simulation, so it declares a calculation range (`_data_range`) rather than measured points:

```edi
data_cu_ka

_edi.schema_version 6

_experiment_type.sample_form powder
_experiment_type.beam_mode "constant wavelength"
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg

_scattering_source.xray_form_factor it1992
_scattering_source.xray_dispersion sasaki1989

_instrument.setup_wavelength 1.54056
_instrument.calib_twotheta_offset 0.

_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u 0.048457
_instrument_profile.broad_gauss_v -0.083053
_instrument_profile.broad_gauss_w 0.04
_instrument_profile.broad_lorentz_x 0.
_instrument_profile.broad_lorentz_y 0.049268

_data_range.two_theta_min 10.
_data_range.two_theta_max 150.
_data_range.two_theta_step 0.02

loop_
_linked_structure.structure_id
_linked_structure.scale
lif 0.01
```

A measured experiment instead carries a background definition and a `loop_` of measured points with their uncertainties. See [data formats](../data-formats.md).

Configure experiments in the [<span class="ed-interface-icons" aria-hidden="true">:ed-graphics:</span> <span class="ed-icon-text">Application</span>](../../application/experiment/experiments.md){ .ed-interface-link .ed-icon-label } or [<span class="ed-interface-icons" aria-hidden="true">:simple-python:</span> <span class="ed-icon-text">Python</span>](../../python/experiments.md){ .ed-interface-link .ed-icon-label }, then [use the saved experiments from Command line](../../cli/experiments.md).
