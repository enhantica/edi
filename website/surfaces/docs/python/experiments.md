# :ed-experiment: Experiments and data

An experiment describes the measurement and the model used to calculate it. For powder diffraction, that includes instrument and peak-profile settings, background, exclusions and linked structures.

The shared [Experiment](../user-guide/analysis-workflow/experiment.md) chapter explains the scientific model; the steps below describe this interface.

## Inspect a project

```python
import edi

project = edi.Project.load('path/to/project')

for experiment in project.experiments:
    print(experiment.name)
```

Keep experimental settings with the measurement they describe. Structural parameters belong to a structure, while [wavelength and zero shift](../physics/calibration.md) and [profile parameters](../physics/profiles/index.md) belong to the experiment model.

Choose the profile function with `experiment.peak_profile.function`. The peak profile also
holds the cutoff in widths and any pseudo-Voigt mixing terms. Use
`experiment.instrument_profile` to set the coefficients for that function, such as
`broad_gauss_u`. A linked phase's own size and strain terms are in
`experiment.microstructure[structure_id]`.

## Read a measured powder pattern

For a loaded powder experiment, its data exposes measured intensities and their uncertainties. After a calculation it also carries the calculated intensities:

```python
project.analysis.calculate()

for experiment in project.experiments:
    pattern = experiment.data
    if pattern is not None:
        print(experiment.name, len(pattern.intensity_calc))
```

This snippet is limited to the powder-pattern data view. Single-crystal experiments carry reflections and require the corresponding reflection API.

## Construct an experiment from a data file

For a constant-wavelength neutron powder measurement:

```python
experiment = edi.ExperimentFactory.from_data_path(
    name='measurement',
    data_path='measurement.xye',
    sample_form='powder',
    beam_mode='constant wavelength',
    radiation_probe='neutron',
)
```

The powder reader accepts plain `x y` or `x y sigma` rows, separated by whitespace or commas. Numbers with a decimal comma (`10,02`) are read too, with spaces, tabs or semicolons between the columns; a file whose commas could mean either is refused. It skips nonnumeric lines, estimates uncertainty when omitted, drops nonpositive intensities, sorts the axis and keeps the first repeated-axis point. Review the resulting data when converting an unfamiliar file.

The factory creates the experiment and reads its data. You still need to choose its instrument/profile settings and link a structure before treating it as a complete model.

A [GSAS data file](../user-guide/data-formats.md#gsas) of one bank loads with `from_data_path`, and one of several banks with `ExperimentFactory.banks_from_data_path`, which returns one experiment per bank.

`from_data_path` also reads a NeXus or HDF5 pattern (`.nxs`, `.nx5`, `.h5`, `.hdf5`), with the wavelength or the bank's d-to-TOF calibration the file gives. For a series (a signal with two dimensions) it reads the first pattern only; to fit a series point by point, open a project whose scan already declares the file, for example one set up in the desktop app, and fit it in a scan mode:

```python
project = edi.Project.load('series-project')
project.analysis.fitting_mode = 'sequential'
project.analysis.fit()
```

 A time-of-flight file of several banks gives one experiment per bank:

```python
banks = edi.ExperimentFactory.banks_from_data_path(
    name='measurement',
    data_path='measurement.nxs',
    beam_mode='time-of-flight',
    radiation_probe='neutron',
)
```

Each experiment is named `<name>_bank<k>` (for a group `data_bank<k>`) or `<name>_<group>` after its NXdata group, with its own pattern and calibration.

## Values the data file cannot supply

A measured-data file does not say everything the experiment needs: a plain pattern names no wavelength, and a time-of-flight pattern holds times, not the bank's d-to-TOF conversion. `essential_values()` lists these values, as the app's loading popup asks them:

```python
for value in experiment.essential_values():
    print(value['label'], value['value'], value['unit'], 'known' if value['known'] else 'to set')
```

Each row is a dict with `item`, `label`, `unit`, `value`, `known` (set by you, a file or a project, not the start value of a new experiment), `present` and `optional`. For X-ray powder data the list also has the second wavelength and its ratio, which may stay empty. Set a value through its parameter, for example `experiment.instrument.setup_wavelength.value = 1.494`.

The app's automatic starting steps are available too:

```python
experiment.excluded_regions.auto_detect()  # the direct beam of CW data, the noisy ends of TOF data
experiment.background.auto_estimate()
```

`auto_detect()` replaces the excluded regions with the detected ones and returns them; when it finds none, the regions stay as they are. Single-crystal data have no detected regions.

## Read an experiment from CIF

```python
experiment = edi.ExperimentFactory.from_cif_path('experiment.cif')
project.experiments.add_from_cif_path('experiment.cif')
```

Both read a CIF or `.edi` file with the experiment's type, instrument, peak profile, background, excluded regions, linked structures and measured points. `from_cif_str` and `add_from_cif_str` take the text instead. An experiment added to a project must link structures the project holds; otherwise the import is refused and the project is left as it was. Imported values start fixed, and items EasyDiffraction does not read come back as warnings. See [CIF files](../user-guide/data-formats.md#cif-files).

`experiment.instrument.facility` and `experiment.instrument.name` say where the measurement was made, `?` when unknown. `experiment.experiment_type.dimensionality` is `1d`, and `experiment.experiment_type.polarisation` is `unpolarised` for neutrons and `.` for X-rays; each accepts only that value.

## Measured data or a simulation range

A measured pattern supports comparison and fitting. A simulation range supports a forward calculation without observations. A project can contain both kinds; fitting uses experiments with measured data.

Read [calculate a pattern](calculate.md) or [load and fit](fit.md) for the next step.
