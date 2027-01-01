"""A data file of zero counts is read and shown, and never fitted as if it held a signal."""

import csv
import re
import subprocess
import warnings
from pathlib import Path

import edi
import pytest

from tests.fixtures import phase_scan, zero_counts
from tests.system.py.test_surface_roughness import standalone_command

ROOT = Path(__file__).resolve().parents[3]
PLACES = {'first': ('01.xy',), 'middle': ('02.xy',), 'every': zero_counts.FILES}
# The ways to say that a file holds nothing above zero.
NO_SIGNAL = r'(?i)\bzeros?\b|\bno (?:point|intensity|count|signal)'
LEFT_OUT = NO_SIGNAL + r'|\bskip|\bleft out\b|\bnot fitted\b'
MODES = ('sequential', 'independent')


def rows(path):
    if not path.is_file():
        return []
    with path.open(newline='') as source:
        return list(csv.DictReader(source))


def spoken(text, folder):
    """What was said, without the folder of this test, whose name has words of its own."""
    return text.replace(str(folder), '')


def sentences(text):
    return [part.strip() for part in re.split(r'(?<=[.!?])\s|\n', text) if part.strip()]


def command_fit(directory):
    return subprocess.run(
        [*standalone_command(), 'fit', str(directory)],
        text=True,
        capture_output=True,
        check=False,
        timeout=30,
    )


def scales(project):
    return [link.scale.value for link in project.experiment.linked_structures]


@pytest.mark.parametrize('mode', MODES)
@pytest.mark.parametrize('place', PLACES)
def test_a_scan_is_fitted_as_without_its_files_of_zeros(tmp_path, mode, place):
    zero = PLACES[place]
    directory = zero_counts.scan(tmp_path / 'with', zero, mode)
    project = edi.Project.load(directory)
    project.calculate()
    if place == 'every':
        said = None
        try:
            project.analysis.fit()
        except (RuntimeError, ValueError) as refusal:
            said = str(refusal)
        assert said is None or 'zero' in said, 'A refused scan says its files hold only zeros'
        assert not rows(directory / 'analysis/results.csv'), 'No file of zeros has a fitted row'
    else:
        project.analysis.fit()
        control = zero_counts.scan(tmp_path / 'without', zero, mode, left_out=True)
        edi.Project.load(control).analysis.fit()
        fitted = rows(directory / 'analysis/results.csv')
        assert len(fitted) == 2, 'The two measured files are fitted'
        assert fitted == rows(control / 'analysis/results.csv'), (
            'The measured files are fitted as in a scan without the file of zeros'
        )
    notes = rows(directory / 'analysis/scan-notes.csv')
    assert {Path(row['file_path']).name for row in notes if row['skipped_dataset'] == 'True'} == (
        set(zero)
    ), 'Each file of zeros is listed by its name, and no other'


@pytest.mark.parametrize('place', PLACES)
def test_the_command_line_names_a_skipped_file_of_zeros(tmp_path, place):
    zero = PLACES[place]
    result = command_fit(zero_counts.scan(tmp_path / 'scan', zero))
    said = spoken(result.stdout + result.stderr, tmp_path)
    assert re.search(NO_SIGNAL, said), f'The command line says why a file was skipped: {said}'
    if place == 'every':
        assert result.returncode, 'A scan without one fitted file does not end as a success'
        assert re.search(r'(?i)\b(?:no|none|not)\b.*\bfitted\b', said), (
            f'It says that no file was fitted: {said}'
        )
    else:
        assert result.returncode == 0, 'The other files are fitted'
        left_out = [line for line in said.splitlines() if re.search(LEFT_OUT, line)]
        assert any(zero[0] in line for line in left_out), (
            f'One line names the skipped file {zero[0]} and says that or why it was left out: {said}'
        )
        assert not any(
            name in line for line in left_out for name in zero_counts.FILES if name not in zero
        ), f'No measured file is named as skipped: {said}'


@pytest.mark.parametrize('uncertainty', zero_counts.UNCERTAINTIES)
def test_a_data_file_of_zeros_is_read(tmp_path, uncertainty):
    file = tmp_path / 'beam-off.xye'
    file.write_text(zero_counts.beam_off(zero_counts.UNCERTAINTIES[uncertainty]))
    experiment = edi.ExperimentFactory.from_data_path(
        name='pattern',
        data_path=str(file),
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        scattering_type='bragg',
    )
    assert list(experiment.data.intensity_meas) == [0.0] * len(phase_scan.support.grid()), (
        'Every count of zero is read and can be drawn'
    )


@pytest.mark.parametrize('surface', ['python', 'command line'])
def test_a_fit_of_zeros_alone_is_refused(tmp_path, surface):
    directory = zero_counts.alone(tmp_path / 'project')
    before = {path: path.read_bytes() for path in directory.rglob('*') if path.is_file()}
    project = edi.Project.load(directory)
    project.calculate()
    assert list(project.experiment.data.intensity_meas) == [0.0] * len(
        phase_scan.support.grid()
    ), 'The zeros can be drawn'
    start = scales(project)
    if surface == 'python':
        with pytest.raises((RuntimeError, ValueError)) as refusal:
            project.analysis.fit()
        said = spoken(str(refusal.value), tmp_path)
        assert scales(project) == start, 'A refused fit changes no value'
    else:
        result = command_fit(directory)
        said = spoken(result.stdout + result.stderr, tmp_path)
        assert result.returncode, f'A fit of zeros does not end as a success: {said}'
    named = [line for line in sentences(said) if 'pattern' in line]
    assert any(re.search(NO_SIGNAL, line) for line in named), (
        f'One plain sentence names the experiment and its zero counts: {said}'
    )
    assert {
        path: path.read_bytes() for path in directory.rglob('*') if path.is_file()
    } == before, 'A refused fit writes nothing'


def test_a_background_of_zeros_is_not_estimated(tmp_path, capfd):
    project = edi.Project.load(zero_counts.alone(tmp_path / 'project'))
    project.calculate()
    capfd.readouterr()
    said = ''
    with warnings.catch_warnings(record=True) as warned:
        warnings.simplefilter('always')
        try:
            project.experiment.background_estimate.mode = 'auto'
            project.calculate()
        except (RuntimeError, ValueError) as refusal:
            said = str(refusal)
    captured = capfd.readouterr()
    said += captured.out + captured.err + ''.join(str(one.message) for one in warned)
    said = spoken(said, tmp_path)
    assert [(one.position, one.intensity.value) for one in project.experiment.background] == list(
        zero_counts.BACKGROUND
    ), 'An estimate that cannot be made leaves the background as it was'
    assert any('background' in line and 'pattern' in line for line in sentences(said)), (
        f'A sentence says that the background of this experiment was not estimated: {said!r}'
    )


@pytest.mark.parametrize('mode', MODES)
@pytest.mark.parametrize('uncertainty', zero_counts.UNCERTAINTIES)
def test_some_zero_points_do_not_skip_a_file(tmp_path, mode, uncertainty):
    clean = phase_scan.materialize(tmp_path / 'clean', mode)
    some = phase_scan.materialize(tmp_path / 'some', mode)
    file = some / 'experiments/scan/02.xy'
    first, rest = file.read_text().split('\n', 1)
    written = f'25.1234 0 {zero_counts.UNCERTAINTIES[uncertainty]}'.rstrip()
    file.write_text(f'{first}\n{written}\n{rest}')
    for directory in (clean, some):
        edi.Project.load(directory).analysis.fit()
    fitted = rows(some / 'analysis/results.csv')
    assert [Path(row['file_path']).name for row in fitted] == list(zero_counts.FILES), (
        'A file with one point of zero counts is fitted like the others'
    )
    if uncertainty == 'one':
        for name, value in zip(('alpha', 'beta'), phase_scan.COEFFICIENTS[1], strict=True):
            assert float(fitted[1][f'pattern.linked_structure.{name}.scale']) == pytest.approx(
                value, rel=1e-6
            ), 'A zero between the peaks leaves the authored scale'
    else:
        assert fitted == rows(clean / 'analysis/results.csv'), (
            'A zero nothing weighs takes no part in the fit'
        )
    assert not any(
        row['skipped_dataset'] == 'True' for row in rows(some / 'analysis/scan-notes.csv')
    ), 'No file is skipped'
