"""A Jana X-ray job and a cryspy file give the beam its polarisation, or the import says so."""

import re
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures'
CRYSPY = FIXTURES / 'project_imports/cryspy-pbso4.rcif'


def _jana(tmp_path, *edits):
    folder = tmp_path / 'jana'
    shutil.copytree(FIXTURES / 'legacy_powder_projects/jana', folder)
    for name, before, after in edits:
        text = (folder / name).read_text(encoding='ascii')
        assert text.count(before) == 1, f'{name} holds {before!r} once'
        (folder / name).write_text(text.replace(before, after), encoding='ascii')
    return folder / 'one.m50'


def _loaded(path, capfd):
    capfd.readouterr()
    project = edi.Project.load(path)
    notes = capfd.readouterr().err.splitlines()
    return project, [line for line in notes if 'polari' in line.lower()]


def _beam(project):
    instrument = project.experiments[0].instrument
    coefficient = instrument.setup_polarization_coefficient
    return coefficient.value, coefficient.free, instrument.setup_monochromator_twotheta


def test_a_jana_job_is_taken_as_an_unpolarised_beam(tmp_path, capfd):
    project, notes = _loaded(_jana(tmp_path), capfd)
    value, free, monochromator = _beam(project)
    assert (value, free) == (0.5, False), 'A laboratory tube gives an unpolarised beam'
    assert monochromator is None or monochromator.value == 0, 'The job names no monochromator'
    assert len(notes) == 1, 'One note tells what the import assumes'
    assert re.search(r'unpolarised.*coefficient 0\.5.*to 0 for a synchrotron', notes[0]), (
        'The note gives the value taken and the one for a synchrotron beam'
    )
    project.save_as(tmp_path / 'saved')
    assert _beam(edi.Project.load(tmp_path / 'saved'))[:2] == (0.5, False), (
        'The saved project keeps the coefficient'
    )


def test_the_unpolarised_beam_has_the_closed_form_factor_at_each_peak(tmp_path):
    points = ''.join(f'{angle:.2f} 100 10\n' for angle in np.arange(40, 120, 0.02))
    text = (FIXTURES / 'legacy_powder_projects/jana/one.m90').read_text(encoding='ascii')
    measured = text.split('Data Block1\n')[1]
    project = edi.Project.load(_jana(tmp_path, ('one.m90', measured, points)))
    experiment = project.experiments[0]
    patterns = []
    for coefficient in (None, 0.0):
        if coefficient is not None:
            experiment.instrument.setup_polarization_coefficient.value = coefficient
        project.analysis.calculate()
        data = experiment.data
        patterns.append(np.array(data.intensity_calc) - np.array(data.intensity_bkg))
    imported, polarised = patterns
    angle = np.array(data.two_theta)
    inner = polarised[1:-1]
    tops = np.flatnonzero(
        (inner > polarised[:-2]) & (inner > polarised[2:]) & (inner > polarised.max() / 20)
    )
    assert len(tops) > 20, 'The range holds many clear peaks'
    tops += 1
    expected = (1 + np.cos(np.radians(angle[tops])) ** 2) / 2
    assert expected.min() < 0.51, 'The range reaches 90 degrees, where the factor is one half'
    assert imported[tops] / polarised[tops] == pytest.approx(expected, abs=2e-3), (
        'An unpolarised beam gives each peak the factor (1 + cos² 2θ) / 2'
    )


@pytest.mark.parametrize(
    'settings',
    ['lambda 1.54178\nlpfactor 1\nmonangle 13.28\n', 'lambda 1.54178 lpfactor 1 monangle 13.28\n'],
    ids=['own-lines', 'after-lambda'],
)
def test_polarisation_settings_of_the_m50_are_named_and_not_used(tmp_path, capfd, settings):
    source = _jana(tmp_path, ('one.m50', 'unitsnumb 1\n', 'unitsnumb 1\n' + settings))
    project, notes = _loaded(source, capfd)
    assert _beam(project)[:2] == (0.5, False), 'The settings change nothing'
    assert len(notes) == 1, 'One note tells about the polarisation'
    assert 'one.m50' in notes[0], 'The note names the file'
    assert 'not used: lpfactor 1, monangle 13.28.' in notes[0], (
        'The note names both settings with their values'
    )


def test_a_title_with_the_name_of_a_setting_is_no_setting(tmp_path, capfd):
    source = _jana(tmp_path, ('one.m50', 'title Two-site powder', 'title Test of lpfactor 1'))
    _, notes = _loaded(source, capfd)
    assert len(notes) == 1, 'The import still tells which beam it assumes'
    assert 'lpfactor' not in notes[0], 'A title is no setting'


def _cryspy(tmp_path, coefficient):
    text = CRYSPY.read_text(encoding='utf-8')
    assert text.count('_setup_K 0.0\n') == 1, 'The file states no polarisation'
    path = tmp_path / 'pbso4.rcif'
    path.write_text(text.replace('_setup_K 0.0\n', f'_setup_K {coefficient}\n'), encoding='utf-8')
    return path


def test_a_cryspy_file_with_a_polarisation_is_refused(tmp_path):
    with pytest.raises(edi.IoError, match=r'polarization correction \(_setup_K not 0\)'):
        edi.Project.load(_cryspy(tmp_path, '0.5'))


def test_a_cryspy_file_without_polarisation_loads(tmp_path):
    assert '_setup_cthm 0.91000' in CRYSPY.read_text(encoding='utf-8'), 'The angle is given'
    project = edi.Project.load(_cryspy(tmp_path, '0.0'))
    assert len(project.structures) == 1, 'The angle alone changes nothing and stops nothing'
