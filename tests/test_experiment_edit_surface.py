# SPDX-License-Identifier: BSD-3-Clause
"""Inventory experiment edits and exercise the observation and calibration boundaries."""

import argparse
import inspect
import operator
import re
import shutil
import subprocess
from importlib import import_module
from pathlib import Path

import edi
import pytest
from edi.__main__ import build_parser

ROOT = Path(__file__).resolve().parents[1]
CERIA = ROOT / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin/project'
STANDARD = CERIA / 'experiments/standard.edi'

# A plus marks a writable property. Each entry gives the nearest listed base and its own names.
SURFACE = {
    'Experiments': (
        None,
        """
        __contains__ __delitem__ __getitem__ __iter__ __len__ add add_from_cif_path
        add_from_cif_str add_from_data_path add_from_edi_path clear create items keys
        names remove show_names values
        """,
    ),
    'ExperimentBase': (
        None,
        """
        dataset_weight+ experiment_type+ extracted_intensities linked_structure+
        linked_structures name+ neutron_scattering_length+ parameters special_reflections
        xray_dispersion+ xray_form_factor+
        """,
    ),
    'ScExperimentBase': ('ExperimentBase', ''),
    'PdExperimentBase': (
        'ExperimentBase',
        """
        apparent_sizes crystallite data+ data_range essential_values excluded_reflections+
        excluded_region_ids excluded_regions+ extinction instrument_file
        instrument_file_note instrument_profile load_instrument_file peak_profile refln
        reflns_absences+ reflns_merge+ save_instrument_file
        unmeasured_points unmeasured_regions
        """,
    ),
    'BraggPdExperiment': (
        'PdExperimentBase',
        """
        absorption background+ background_estimate background_origin+ background_terms+
        background_type+ background_x_max+ background_x_min+ instrument microstructure
        microstructure_shape microstructure_size_coefficients
        microstructure_strain_coefficients preferred_orientation surface_roughness
        surface_roughness_type+
        """,
    ),
    'ExperimentType': (
        None,
        """
        beam_mode+ dimensionality+ polarisation+ radiation_probe+ sample_form+
        scattering_type+
        """,
    ),
    'ExperimentFactory': (
        None,
        """
        banks_from_data_path create create_default_for default_tag from_cif_path
        from_cif_str from_data_path from_dict from_scratch register registry supported_tags
        """,
    ),
    'PdDataBase': (
        None,
        """
        axis calc_status calculated_not_physical component_intensities_magnetic
        component_intensities_net component_intensities_nuclear component_presentation_order
        d_spacing intensity_bkg intensity_calc intensity_meas+ intensity_meas_su+
        """,
    ),
    'PdCwlData': ('PdDataBase', 'two_theta+'),
    'PdTofData': ('PdDataBase', 'time_of_flight+'),
    'CwlPdDataRange': (
        None,
        """
        two_theta_inc+ two_theta_max+ two_theta_min+ x_max x_min x_step
        """,
    ),
    'TofPdDataRange': (
        None,
        """
        time_of_flight_inc+ time_of_flight_max+ time_of_flight_min+ x_max x_min x_step
        """,
    ),
    'ScDataRange': (None, 'sin_theta_over_lambda_max+'),
    'ReflnDataBase': (
        None,
        """
        d_spacing index_h index_k index_l intensity_calc intensity_meas intensity_meas_su
        sin_theta_over_lambda
        """,
    ),
    'CwlReflnData': ('ReflnDataBase', ''),
    'TofReflnData': ('ReflnDataBase', 'wavelength'),
    'PowderReflnDataBase': (
        None,
        """
        d_spacing f_calc f_m_perp_squared_calc f_squared_calc f_squared_total_calc id
        index_h index_k index_l sin_theta_over_lambda size_larea size_lvol strain
        structure_id
        """,
    ),
    'PowderCwlReflnData': ('PowderReflnDataBase', 'two_theta'),
    'PowderTofReflnData': ('PowderReflnDataBase', 'time_of_flight'),
    'InstrumentBase': (None, 'facility+ name+ parameters'),
    'CwlInstrumentBase': ('InstrumentBase', ''),
    'CwlPdInstrumentBase': ('CwlInstrumentBase', ''),
    'CwlPdNeutronInstrument': (
        'CwlPdInstrumentBase',
        """
        calib_sample_displacement+ calib_sample_transparency+ calib_twotheta_offset+
        setup_wavelength+
        """,
    ),
    'CwlPdXrayInstrument': (
        'CwlPdInstrumentBase',
        """
        calib_sample_displacement+ calib_sample_transparency+ calib_twotheta_offset+
        setup_monochromator_twotheta+ setup_polarization_coefficient+ setup_wavelength+
        setup_wavelength_2+ setup_wavelength_2_to_1_ratio+
        """,
    ),
    'TofPdInstrument': (
        'InstrumentBase',
        """
        calib_d_to_tof_linear+ calib_d_to_tof_offset+ calib_d_to_tof_quadratic+
        calib_d_to_tof_reciprocal+ setup_twotheta_bank+
        """,
    ),
    'InstrumentFactory': (
        None,
        """
        create create_default_for default_tag register registry supported_tags
        """,
    ),
    'PeakBase': (None, 'parameters'),
    'CwlGaussian': (
        'PeakBase',
        """
        broad_gauss_u+ broad_gauss_v+ broad_gauss_w+
        """,
    ),
    'CwlLorentzian': (
        'PeakBase',
        """
        broad_gauss_u+ broad_gauss_v+ broad_gauss_w+
        """,
    ),
    'CwlPseudoVoigt': (
        'PeakBase',
        """
        broad_gauss_u+ broad_gauss_v+ broad_gauss_w+
        """,
    ),
    'CwlTchPseudoVoigt': (
        'PeakBase',
        """
        broad_gauss_u+ broad_gauss_v+ broad_gauss_w+ broad_lorentz_x+ broad_lorentz_y+
        broad_lorentz_z+
        """,
    ),
    'CwlTchPseudoVoigtFcj': (
        'PeakBase',
        """
        asym_fcj_dl+ asym_fcj_sl+ broad_gauss_u+ broad_gauss_v+ broad_gauss_w+
        broad_lorentz_x+ broad_lorentz_y+ broad_lorentz_z+
        """,
    ),
    'CwlPseudoVoigtFcj': (
        'PeakBase',
        """
        asym_fcj_dl+ asym_fcj_sl+ broad_gauss_u+ broad_gauss_v+ broad_gauss_w+
        """,
    ),
    'CwlPseudoVoigtBerarBaldinozzi': (
        'PeakBase',
        """
        asym_bb_a0+ asym_bb_a1+ asym_bb_b0+ asym_bb_b1+ asym_bb_limit+ broad_gauss_u+
        broad_gauss_v+ broad_gauss_w+
        """,
    ),
    'TofJorgensen': (
        'PeakBase',
        """
        broad_gauss_sigma_0+ broad_gauss_sigma_1+ broad_gauss_sigma_2+ decay_beta_0+
        decay_beta_1+ rise_alpha_0+ rise_alpha_1+
        """,
    ),
    'TofJorgensenVonDreele': (
        'TofJorgensen',
        """
        broad_lorentz_gamma_0+ broad_lorentz_gamma_1+ broad_lorentz_gamma_2+
        """,
    ),
    'TofPseudoVoigt': (
        'PeakBase',
        """
        broad_gauss_sigma_0+ broad_gauss_sigma_1+ broad_gauss_sigma_2+
        broad_lorentz_gamma_0+ broad_lorentz_gamma_1+ broad_lorentz_gamma_2+
        """,
    ),
    'Parameter': (
        None,
        """
        description fitted free+ is_attached max_value min_value name shared+ start_uncertainty+
        start_uncertainty_state+ start_value+ symmetry_constrained uncertainty+ uncertainty_state+
        units user_constrained value+
        """,
    ),
    'ExperimentSet': (
        None,
        """
        id members phase_ratios_shared+ share shared template unshare
        """,
    ),
    'ExperimentSets': (None, '__getitem__ __iter__ __len__ create keys'),
}

PROTOCOLS = {'__getitem__', '__setitem__', '__delitem__', '__iter__', '__len__', '__contains__'}


def expected_members(name):
    base, own = SURFACE[name]
    return set(own.split()) | (expected_members(base) if base else set())


@pytest.mark.parametrize('name', SURFACE)
def test_experiment_edit_surface(name):
    cls = getattr(import_module('edi._edi'), name, None) or getattr(edi, name)
    members = set()
    for member in dir(cls):
        if member.startswith('_') and member not in PROTOCOLS:
            continue
        descriptor = inspect.getattr_static(cls, member)
        members.add(
            member + '+' if isinstance(descriptor, property) and descriptor.fset else member
        )
    assert members == expected_members(name)


def test_calibrated_standard_cannot_be_overwritten(tmp_path):
    original = shutil.copytree(CERIA, tmp_path / 'ceria')
    project = edi.Project.load(original)
    project.analysis.fit()
    held = project.experiments['standard']
    fitted_width = held.instrument_profile.broad_gauss_w.value
    counts = list(held.data.intensity_meas)
    irf = tmp_path / 'standard.irf'
    held.save_instrument_file(str(irf))
    held.load_instrument_file(str(irf))
    incoming = edi.ExperimentFactory.from_cif_path(STANDARD)
    xy = tmp_path / 'incoming.xye'
    xy.write_text('20 100 10\n21 121 11\n22 144 12\n')
    for add in (
        lambda: project.experiments.add(incoming),
        lambda: project.experiments.add_from_edi_path(STANDARD),
        lambda: project.experiments.add_from_cif_path(STANDARD),
        lambda: project.experiments.add_from_cif_str(STANDARD.read_text()),
        lambda: project.experiments.add_from_data_path(name='standard', data_path=xy),
        lambda: project.experiments.create(name='standard'),
    ):
        with pytest.raises(
            (ValueError, RuntimeError), match=r'standard.*(already in the project|new experiment)'
        ):
            add()
    with pytest.raises((AttributeError, TypeError)):
        operator.setitem(project.experiments, 'standard', incoming)
    # The single-row shortcut addresses the first experiment, regardless of its name.
    first_name = project.experiments[0].name
    if first_name != held.name:
        project.experiments[0].load_instrument_file(str(irf))
    with pytest.raises(ValueError, match=rf'{first_name}.*new experiment'):
        project.experiment = incoming
    assert project.experiments['standard'].instrument_profile.broad_gauss_w.value == fitted_width
    assert list(project.experiments['standard'].data.intensity_meas) == counts
    fresh = edi.Project(name='fresh')
    fresh.experiment = incoming
    assert fresh.experiment.name == 'standard'


@pytest.mark.parametrize('loader', ['add_from_cif_str', 'add_from_cif_path', 'add_from_edi_path'])
def test_native_text_import_keeps_the_held_experiments_source(tmp_path, loader):
    project = edi.Project.load(CERIA)
    held = project.experiments['standard']
    observations = held.data.intensity_meas
    content = STANDARD.read_text() + (
        '\n_instrument_file.name different.irf\n'
        '_instrument_file.format fullprof-irf\n'
        '_instrument_file.bank 2\n'
        "_instrument_file.note 'imported calibration'\n"
    )
    source = tmp_path / 'incoming.edi'
    source.write_text(content)
    with pytest.raises((ValueError, RuntimeError), match=r'standard.*already in the project'):
        getattr(project.experiments, loader)(content if loader == 'add_from_cif_str' else source)
    assert held.instrument_file is None
    assert held.data.intensity_meas == observations

    content = content.replace('data_standard', 'data_incoming', 1)
    source.write_text(content)
    getattr(project.experiments, loader)(content if loader == 'add_from_cif_str' else source)
    assert project.experiments['incoming'].instrument_file == 'different.irf'
    assert project.experiments['incoming'].instrument_file_note == 'imported calibration'


@pytest.mark.parametrize(
    ('beam', 'axis', 'data_class', 'points'),
    [
        ('constant wavelength', 'two_theta', edi.PdCwlData, [20, 21, 22]),
        ('time-of-flight', 'time_of_flight', edi.PdTofData, [2000, 2100, 2200]),
    ],
)
def test_existing_experiment_accepts_measured_data(tmp_path, beam, axis, data_class, points):
    experiment = edi.ExperimentFactory.from_scratch(name='sample', beam_mode=beam)
    if axis == 'two_theta':
        experiment.instrument.setup_wavelength = 1.54
    else:
        experiment.instrument.calib_d_to_tof_linear = 10000
    experiment.data = data_class(**{axis: points}, intensity_meas=[], intensity_meas_su=[])
    current = experiment.data
    current.intensity_meas = [100, 121, 144]
    current.intensity_meas_su = [10, 11, 12]
    assert list(experiment.data.intensity_meas) == [100, 121, 144]
    assert list(experiment.data.intensity_meas_su) == [10, 11, 12]
    new_points = [point + 1 for point in points]
    experiment.data = data_class(
        **{axis: new_points}, intensity_meas=[144, 121, 100], intensity_meas_su=[12, 11, 10]
    )
    current.intensity_meas = [12, 13, 14]
    assert list(experiment.data.axis()) == new_points
    assert list(experiment.data.intensity_meas) == [144, 121, 100]
    assert list(experiment.data.intensity_meas_su) == [12, 11, 10]
    with pytest.raises(ValueError, match=r'sample.*measured data'):
        setattr(experiment.data_range, f'{axis}_min', points[0] + 1)
    project = edi.Project(name='observations')
    project.structures.add_from_edi_path(CERIA / 'structures/annealed.edi')
    link = edi.LinkedStructure()
    link.structure_id = 'annealed'
    experiment.linked_structures.add(link)
    project.experiments.add(experiment)
    project.save_as(tmp_path / 'observations')
    reread = edi.Project.load(tmp_path / 'observations').experiments['sample'].data
    assert list(reread.axis()) == new_points
    assert list(reread.intensity_meas) == [144, 121, 100]
    assert list(reread.intensity_meas_su) == [12, 11, 10]


def test_linked_observations_remain_linked_on_save(tmp_path):
    folder = shutil.copytree(CERIA, tmp_path / 'linked')
    data = '20 100 10\n21 121 11\n22 144 12\n'
    (folder / 'standard.xye').write_text(data)
    native = folder / 'experiments/standard.edi'
    setup = native.read_text().partition('\nloop_\n_data.two_theta\n')[0]
    native.write_text(f'{setup}\n_data_source.path standard.xye\n')
    project = edi.Project.load(folder)
    experiment = project.experiments['standard']
    assert list(experiment.data.intensity_meas) == [100, 121, 144]
    project.save()
    assert (folder / 'standard.xye').read_text() == data
    assert list(edi.Project.load(folder).experiments['standard'].data.intensity_meas) == [
        100,
        121,
        144,
    ]


def test_calibrated_type_and_parameter_slots(tmp_path):
    standard = edi.ExperimentFactory.from_cif_path(STANDARD)
    instrument_path = tmp_path / 'lemans.irf'
    standard.save_instrument_file(str(instrument_path))
    sample = edi.ExperimentFactory.from_scratch(
        name='sample', beam_mode='constant wavelength', radiation_probe='xray'
    )
    sample.load_instrument_file(str(instrument_path))
    held_type = sample.experiment_type
    for field, value in (
        ('radiation_probe', edi.RadiationProbeEnum.NEUTRON),
        ('beam_mode', edi.BeamModeEnum.TIME_OF_FLIGHT),
        ('sample_form', edi.SampleFormEnum.SINGLE_CRYSTAL),
        ('scattering_type', edi.ScatteringTypeEnum.TOTAL),
    ):
        with pytest.raises(ValueError, match=r'sample.*calibrated instrument'):
            setattr(held_type, field, value)
    with pytest.raises(ValueError, match=r'sample.*calibrated instrument'):
        sample.experiment_type = edi.ExperimentType()
    # A loaded value is an ordinary parameter, fixed until it is freed.
    assert not sample.instrument.setup_wavelength.free
    sample.instrument.setup_wavelength = 1.7
    sample.instrument.setup_wavelength.free = True
    assert sample.instrument.setup_wavelength.value == 1.7
    assert sample.instrument.setup_wavelength.free
    with pytest.raises(ValueError, match=r'sample.*clear setup_wavelength'):
        sample.instrument.setup_wavelength = None
    with pytest.raises(ValueError, match=r'sample.*calibrated peak profile'):
        sample.peak_profile.function = edi.PeakProfileTypeEnum.CWL_GAUSSIAN
    project = edi.Project(name='calibration')
    project.experiment = sample
    with pytest.raises(ValueError, match=r'sample.*new experiment'):
        project.experiment = edi.ExperimentFactory.from_scratch(name='other')


@pytest.mark.parametrize('lock', ['yes', 'all', 'no'])
@pytest.mark.parametrize('named', [True, False])
def test_an_older_project_with_a_locked_instrument_opens_editable(tmp_path, lock, named):
    project = edi.Project.load(shutil.copytree(CERIA, tmp_path / 'ceria'))
    held = project.experiments['standard']
    irf = tmp_path / 'lemans.irf'
    held.save_instrument_file(str(irf))
    held.load_instrument_file(str(irf))
    held.instrument_profile.broad_gauss_w.free = True
    project.save()
    stored = tmp_path / 'ceria' / 'experiments' / 'standard.edi'
    lines = stored.read_text().splitlines()
    record = [line for line in lines if line.startswith('_instrument_file.')]
    at = lines.index(record[0])
    lines = [line for line in lines if line not in record]
    lines[at:at] = [*(record if named else []), f'_instrument_file.locked {lock}']
    stored.write_text('\n'.join(lines) + '\n')

    project = edi.Project.load(tmp_path / 'ceria')
    held = project.experiments['standard']
    assert held.instrument_file == ('lemans.irf' if named else None)
    assert held.instrument_profile.broad_gauss_w.free
    held.instrument_profile.broad_gauss_w.value = 0.05
    held.instrument_profile.broad_gauss_v.free = True
    project.save()
    text = stored.read_text()
    assert '_instrument_file.locked' not in text
    assert ('_instrument_file_item' in text) is named


def test_a_new_experiment_saves_with_a_loaded_instrument(tmp_path):
    instrument_path = tmp_path / 'lemans.irf'
    edi.ExperimentFactory.from_cif_path(STANDARD).save_instrument_file(str(instrument_path))
    sample = edi.ExperimentFactory.from_scratch(
        name='second', beam_mode='constant wavelength', radiation_probe='xray'
    )
    sample.load_instrument_file(str(instrument_path))
    axis = [20.0, 20.1, 20.2]
    sample.data = edi.PdCwlData(two_theta=axis, intensity_meas=axis, intensity_meas_su=axis)
    project = edi.Project.load(shutil.copytree(CERIA, tmp_path / 'ceria'))
    sample.linked_structures.create(structure_id=project.structures.names[0], scale=1)
    project.experiments.add(sample)
    project.save_as(str(tmp_path / 'project'))
    reread = edi.Project.load(tmp_path / 'project').experiments['second']
    assert reread.instrument_file == 'lemans.irf'
    assert reread.instrument.setup_wavelength.value == sample.instrument.setup_wavelength.value


@pytest.mark.parametrize('action', ['lock', 'unlock'])
def test_the_native_instrument_command_knows_no_lock(tmp_path, action):
    project = shutil.copytree(CERIA, tmp_path / 'ceria')
    cli = Path(edi._edi.__file__).resolve().parents[2] / 'cli' / 'easydiffraction'
    cli = cli if cli.is_file() else cli.with_suffix('.exe')
    result = subprocess.run(
        [cli, 'instrument', action, project, 'standard'],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 2
    assert result.stderr.startswith('Usage: edi instrument load')


def test_instrument_cli_lists_only_the_kept_operations():
    subcommands = next(
        action
        for action in build_parser()._actions
        if isinstance(action, argparse._SubParsersAction)
    )
    assert set(subcommands.choices) == {
        'fit',
        'calc',
        'export',
        'undo',
        'instrument',
        'collection',
        'list-data',
        'download-data',
        'list-tutorials',
        'download-tutorial',
        'download-all-tutorials',
        'magnetic',
        'bonds',
        'report',
    }
    instrument = subcommands.choices['instrument']
    actions = next(
        action for action in instrument._actions if isinstance(action, argparse._SubParsersAction)
    )
    assert set(actions.choices) == {'load', 'save'}


APP_CONTROLS = {
    'Pages/Experiment/ExperimentsGroup.qml': """
        datasets.choice datasets.copy datasets.copy.note datasets.fileSeries
        datasets.fileSeries.all datasets.fileSeries.all.note datasets.fileSeries.copy
        datasets.fileSeries.first datasets.leftOut
        datasets.fileSeries.first.note datasets.scan datasets.scan.note
        datasets.separate datasets.separate.note datasets.series datasets.series.groups
        datasets.series.note experiments.color.${row.index} experiments.create
        experiments.datasets.${row.index} experiments.duplicate experiments.fit.${row.index}
        experiments.header.datasets experiments.header.fitted experiments.header.instrument
        experiments.header.name experiments.header.type experiments.instrument.export
        experiments.instrumentExport.${index}
        experiments.instrumentExportMenu experiments.instrumentMenu experiments.list
        experiments.load experiments.load.dataMenu experiments.load.experimentAddress
        experiments.load.experimentFile experiments.load.experimentWeb experiments.load.menu
        experiments.loadData.${row.index} experiments.name.${row.index}
        experiments.remove.${row.index} experiments.row.${index}
        experiments.type.${row.index} group.experiments
    """,
    'Pages/Experiment/ExperimentTypeGroup.qml': """
        ${row.objectName}.beamMode ${row.objectName}.dimensionality
        ${row.objectName}.polarisation ${row.objectName}.radiationProbe
        ${row.objectName}.sampleForm ${row.objectName}.scatteringType experimentType
    """,
    # Download moved from the Experiment sidebar to the main chart's empty state.
    'Pages/Experiment/DataStatusRows.qml': """
        experiments.dataFileNotFound experiments.dataNotFound experiments.locateFile
        experiments.locateFolder
    """,
    'Pages/Experiment/PeakGroup.qml': """
        peak.resolutionTable peak_profile.function
        peak_profile.section.instrument peak_profile.section.microstructure
        peak_profile.width_model
    """,
    'Pages/Experiment/PeakExtrasGroup.qml': """
        peak_profile.cutoff_widths peak_profile.cutoff_widths.auto
    """,
    'Components/TextTab.qml': """
        text.apply text.discard text.highlighter text.refusal text.show text.view
    """,
}


@pytest.mark.parametrize('qml_file', APP_CONTROLS)
def test_experiment_app_control_inventory(qml_file):
    source = (ROOT / 'app/qml' / qml_file).read_text()
    controls = set(re.findall(r'objectName:\s*["`]([^"`]+)["`]', source))
    assert controls == set(APP_CONTROLS[qml_file].split()), (
        'The expected literal controls stay on their Experiment page components'
    )


def test_the_peak_group_neither_repeats_nor_is_locked_by_the_instrument_file():
    # The Function selector stays usable beside an instrument file (ADR-0129, 24 December 2026).
    source = (ROOT / 'app/qml/Pages/Experiment/PeakGroup.qml').read_text()
    assert 'fixes the peak profile' not in source, 'No file locks the peak function'
    assert 'instrument_file.name' not in source, 'The group does not repeat the file name'
