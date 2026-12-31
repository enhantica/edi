"""A local NeXus link cannot change its observation coordinates on a later save."""

import importlib
import re
import shutil
from pathlib import Path

import gemmi
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[3]
NEXUS = ROOT / 'tests/fixtures/online_links'
TEMPLATES = {
    'cw': (
        ROOT / 'tests/fixtures/table_display',
        'experiment',
        'two_theta',
        'setup_wavelength',
    ),
    'tof': (
        ROOT / 'tests/fixtures/projects/pd-neut-tof_cecoal-polaris/project',
        'polaris',
        'time_of_flight',
        'calib_d_to_tof_linear',
    ),
}
UNCALIBRATED = (
    ('cw', 'q_without_wavelength'),
    ('tof', 'tof_d_without_calibration'),
)
CALIBRATED_OR_NATIVE = (
    ('cw', 'q_nm'),
    ('cw', 'cw_calibrated_d'),
    ('tof', 'tof_calibrated_q'),
    ('tof', 'tof_calibrated_d'),
    ('cw', 'centres'),
    ('tof', 'tof_bank'),
)


@pytest.fixture
def library():
    return importlib.import_module('edi')


def source_axis(kind, name):
    coordinates = {
        'q_nm': ('q', (2.0, 3.5)),
        'cw_calibrated_d': ('d', (2.0, 2.5)),
        'tof_calibrated_q': ('q', (2.0, 3.5)),
        'tof_calibrated_d': ('d', (2.0, 2.5)),
    }.get(name)
    if coordinates is None:
        return None
    quantity, source = coordinates
    values = np.asarray(source)
    spacing = 2 * np.pi / values if quantity == 'q' else values
    if kind == 'cw':
        # The fixture specifies 0.15406 nm. Bragg's law uses the same units as d.
        converted = np.rad2deg(2 * np.arcsin(1.5406 / (2 * spacing)))
    else:
        # The file stores DIFC in us/nm, and DIFA and TZERO in angstrom-based units.
        converted = 7476.91 * spacing - 1.54 * spacing**2 - 9.29
    return np.sort(converted)


def check_source_axis(kind, source, observed):
    first = source_axis(kind, source)
    if first is not None:
        np.testing.assert_allclose(
            observed,
            first,
            rtol=0,
            atol=1e-8,
            err_msg='The first read uses the authored Q or d and the Bragg or TOF relation',
        )


def stage(tmp_path, kind, source, *, linked):
    template, name, _, _ = TEMPLATES[kind]
    project = tmp_path / 'project'
    shutil.copytree(template, project)
    experiment = project / 'experiments' / f'{name}.edi'
    data = tmp_path / f'{source}.h5'
    shutil.copyfile(NEXUS / data.name, data)
    if linked:
        document = gemmi.cif.read_file(str(experiment))
        block = document.sole_block()
        for item in list(block):
            if item.loop is not None and '_data.intensity_meas' in item.loop.tags:
                item.erase()
        block.set_pair('_data_source.path', gemmi.cif.quote(str(data)))
        document.write_file(str(experiment))
    return project, experiment, data


@pytest.mark.parametrize(('kind', 'source'), UNCALIBRATED)
def test_python_refuses_a_link_without_file_calibration(tmp_path, capfd, library, kind, source):
    root, experiment, data = stage(tmp_path, kind, source, linked=True)
    _, name, _, _ = TEMPLATES[kind]
    missing = (
        r'(?is)(?=.*\bQ\b)(?=.*needs (?:the |a )?wavelength)'
        if kind == 'cw'
        else r'(?is)(?=.*(?:d_spacing|\bd\b))(?=.*d-to-TOF (?:conversion|calibration))'
    )
    with pytest.raises(
        (library.IoError, ValueError, RuntimeError),
        match=missing,
    ):
        library.ExperimentFactory.from_data_path(
            name=name,
            data_path=data,
            sample_form='powder',
            beam_mode='constant wavelength' if kind == 'cw' else 'time-of-flight',
            radiation_probe='neutron',
            scattering_type='bragg',
        )

    capfd.readouterr()
    project = library.Project.load(root)
    diagnostic = capfd.readouterr().err
    warning = next((line for line in diagnostic.splitlines() if data.name in line), '')
    reason = r'(?i)warning:.*\bno (?:wavelength|d-to-TOF calibration)\b'
    assert re.search(reason, warning) and 'copy data into the project' in warning.lower(), (
        'The saved link warns with the file name, missing calibration and copy advice: '
        + diagnostic
    )
    assert project.experiments[name].data is None, (
        'The opened experiment publishes no observations for the refused link'
    )
    project.save()
    link = gemmi.cif.read_file(str(experiment)).sole_block().find_value('_data_source.path')
    assert link and (root / gemmi.cif.as_string(link)).resolve() == data.resolve(), (
        'Saving the opened project keeps the link to the same external file'
    )
    with pytest.raises(
        (library.IoError, ValueError, RuntimeError),
        match=r'(?is)(?:no measured data|no (?:wavelength|.*calibration) of its own)',
    ):
        project.analysis.fit(verbosity='off')
    assert project.experiments[name].data is None, (
        'The refused fit still has no measured data to publish'
    )


@pytest.mark.parametrize(
    ('beam', 'source'),
    [
        ('constant wavelength', 'q_nm'),
        ('constant wavelength', 'q_without_wavelength'),
        ('time-of-flight', 'tof_calibrated_d'),
        ('time-of-flight', 'tof_d_without_calibration'),
    ],
)
def test_standalone_experiment_from_cif_path_keeps_no_data(tmp_path, library, beam, source):
    data = tmp_path / f'{source}.h5'
    shutil.copyfile(NEXUS / data.name, data)
    experiment_file = tmp_path / 'standalone.edi'
    template = TEMPLATES['cw'][0]
    source_file = (
        template / 'experiments/experiment.edi'
        if beam == 'constant wavelength'
        else ROOT / 'tests/fixtures/c11_t4_cw_selection/cases/tof_valid.edi'
    )
    document = gemmi.cif.read_file(str(source_file))
    block = document.sole_block()
    block.name = 'standalone'
    block.find_loop('_linked_structure.structure_id')[0] = 'structure'
    for item in list(block):
        if item.loop is not None and '_data.intensity_meas' in item.loop.tags:
            item.erase()
    block.set_pair('_data_source.path', data.name)
    document.write_file(str(experiment_file))
    experiment = library.ExperimentFactory.from_cif_path(experiment_file)
    assert experiment.data is None, (
        'The standalone experiment parser holds no measured points from its external link'
    )

    project = library.Project.load(template)
    project.experiments.clear()
    project.experiments.add(experiment)
    with pytest.raises((library.IoError, ValueError, RuntimeError), match=r'(?i)no measured data'):
        project.analysis.fit(verbosity='off')
    assert project.experiments['standalone'].data is None, (
        'Fitting the standalone experiment cannot silently read or publish its external data'
    )


@pytest.mark.parametrize(
    ('kind', 'source', 'linked'),
    [
        *((kind, source, True) for kind, source in CALIBRATED_OR_NATIVE),
        *((kind, source, False) for kind, source in UNCALIBRATED),
    ],
)
def test_nexus_observation_axis_survives_a_change_to_project_calibration(
    tmp_path, library, kind, source, linked
):
    root, experiment, data = stage(tmp_path, kind, source, linked=linked)
    _, name, axis, calibration = TEMPLATES[kind]
    project = library.Project.load(root)
    if not linked:
        # The Python data-path factory uses this reader. Pass the held calibration as the
        # input to copying so these files can be normalized to the measured axis once.
        prepared = library._experiment_with_data_file(project.experiments[name], str(data))
        project.experiments.clear()
        project.experiments.add(prepared)
    exp = project.experiments[name]
    observed = np.asarray(getattr(exp.data, axis)).copy()
    assert observed.size >= 2 and np.isfinite(observed).all(), (
        'The first read publishes the authored finite NeXus observation axis'
    )
    check_source_axis(kind, source, observed)
    setting = getattr(exp.instrument, calibration)
    assert not setting.free, 'The independently authored calibration starts fixed'
    changed = setting.value * 1.001
    assert changed != setting.value, (
        'The full-precision calibration edit differs from the original'
    )
    setting.value = changed
    assert setting.value == changed, 'The experiment applies the chosen calibration before saving'
    project.save()

    assert (
        bool(gemmi.cif.read_file(str(experiment)).sole_block().find_value('_data_source.path'))
        == linked
    ), 'Save retains the external link or embedded observations that the test chose'
    if not linked:
        data.unlink()
    restored = library.Project.load(root)
    reopened = restored.experiments[name]
    assert getattr(reopened.instrument, calibration).value == changed, (
        'Reopening reads the full-precision fixed calibration from the saved model'
    )
    np.testing.assert_array_equal(
        getattr(reopened.data, axis),
        observed,
        err_msg='A change to saved calibration must preserve the first loaded x values',
    )
