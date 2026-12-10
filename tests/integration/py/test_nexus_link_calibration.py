"""A local NeXus link cannot change its observation coordinates on a later save."""

import shutil
from pathlib import Path

import edi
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
        ROOT / 'docs/user/cli/pd-neut-tof_cecoal-polaris/project',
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
    ('tof', 'tof_calibrated_d'),
    ('cw', 'centres'),
    ('tof', 'tof_bank'),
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
def test_python_refuses_a_link_without_file_calibration(tmp_path, kind, source):
    _, experiment, _ = stage(tmp_path, kind, source, linked=True)
    with pytest.raises(
        (edi.IoError, ValueError, RuntimeError),
        match=r'(?is)(?=.*(?:wavelength|calibration))(?=.*copy.*data.*project)',
    ):
        edi.ExperimentFactory.from_cif_path(experiment)


@pytest.mark.parametrize(
    ('kind', 'source', 'linked'),
    [
        *((kind, source, True) for kind, source in CALIBRATED_OR_NATIVE),
        *((kind, source, False) for kind, source in UNCALIBRATED),
    ],
)
def test_nexus_observation_axis_survives_a_change_to_project_calibration(
    tmp_path, kind, source, linked
):
    root, experiment, data = stage(tmp_path, kind, source, linked=linked)
    _, name, axis, calibration = TEMPLATES[kind]
    project = edi.Project.load(root)
    if not linked:
        # The Python data-path factory uses this reader. Pass the held calibration as the
        # input to copying so these files can be normalized to the measured axis once.
        prepared = edi._experiment_with_data_file(project.experiments[name], str(data))
        project.experiments.clear()
        project.experiments.add(prepared)
    exp = project.experiments[name]
    observed = np.asarray(getattr(exp.data, axis)).copy()
    assert observed.size >= 2 and np.isfinite(observed).all(), (
        'The first read publishes the authored finite NeXus observation axis'
    )
    setting = getattr(exp.instrument, calibration)
    changed = setting.value * 1.001
    setting.value = changed
    assert setting.value == pytest.approx(changed, rel=1e-12), (
        'The experiment calibration actually changes before saving'
    )
    project.save()

    assert (
        bool(gemmi.cif.read_file(str(experiment)).sole_block().find_value('_data_source.path'))
        == linked
    ), 'Save retains the external link or embedded observations that the test chose'
    if not linked:
        data.unlink()
    restored = edi.Project.load(root)
    reopened = restored.experiments[name]
    assert getattr(reopened.instrument, calibration).value == pytest.approx(changed, rel=1e-7), (
        'Reopening reads the changed calibration from the saved model'
    )
    np.testing.assert_array_equal(
        getattr(reopened.data, axis),
        observed,
        err_msg='A change to saved calibration must preserve the first loaded x values',
    )
