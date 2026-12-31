"""Edi's own instrument file: written as `.edi`, read as `.edi` or `.cif` (ADR-0129)."""

import os
import re
import shutil
import subprocess
import sys
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest
from fixtures import instrument_cif_source as native

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / 'tests/fixtures/projects'
CW = EXAMPLES / 'pd-neut-cwl_lbco-hrpt/project'
TOF = EXAMPLES / 'pd-neut-tof_si-sepd/project'
XRAY = EXAMPLES / 'pd-xray-cwl_ceo2-round-robin/project'
CRYSTAL = EXAMPLES / 'sc-neut-cwl_tb2ti2o7-heidi/project'
FITTED = EXAMPLES / 'pd-neut-cwl_cosio-d20_scan-162f/project'
NOTE = (
    "The widths in {} may include its sample's broadening, which makes the size and strain "
    'broadening fitted with this instrument too small.'
)
CORRECTION = '_instrument_correction.calib_d_to_tof_linear'


def _cli():
    cli = Path(find_spec('edi._edi').origin).resolve().parents[2] / 'cli/easydiffraction'
    return cli if cli.is_file() else cli.with_suffix('.exe')


def _receiver(tof):
    return edi.ExperimentFactory.from_scratch(
        name='sample',
        beam_mode='time-of-flight' if tof else 'constant wavelength',
        radiation_probe='neutron',
    )


def _experiment(project):
    return next(iter(edi.Project.load(str(project)).experiments))


def _experiment_file(project):
    return next(iter(sorted((project / 'experiments').glob('*.edi'))))


def _numbers(text):
    """The instrument's stated numbers by name, without their uncertainties."""
    rows = re.findall(r'^(_instrument(?:_profile)?\.\S+) +(-?[\d.][^\s(]*)', text, re.MULTILINE)
    return {tag: float(value) for tag, value in rows}


def _instrument(experiment, folder):
    """The instrument's items as edi writes them."""
    folder.mkdir(exist_ok=True)
    target = folder / 'written.edi'
    experiment.save_instrument_file(str(target))
    return target.read_text(encoding='utf-8')


@pytest.mark.parametrize('suffix', ['edi', 'cif'])
@pytest.mark.parametrize('tof', [False, True])
def test_an_instrument_file_loads_under_either_ending(tmp_path, suffix, tof):
    source = _experiment(TOF if tof else CW)
    text = _instrument(source, tmp_path / 'source')
    file = tmp_path / f'mine.{suffix}'
    file.write_text(text, encoding='utf-8')
    receiver = _receiver(tof)
    receiver.load_instrument_file(str(file))
    assert receiver.instrument_file == f'mine.{suffix}'
    assert _instrument(receiver, tmp_path / 'receiver') == text


def test_cif_is_read_and_no_longer_written(tmp_path):
    target = tmp_path / 'mine.cif'
    with pytest.raises(native.ERRORS, match=r'not written; save as \.irf, \.instprm or \.edi'):
        _experiment(CW).save_instrument_file(str(target))
    assert not target.exists()


# The numbers as the experiment's file states them, read here without edi. The last example keeps
# uncertainties beside its values, `0.231(0.0078)`.
@pytest.mark.parametrize('project', [CW, TOF, FITTED], ids=['cw', 'tof', 'fitted'])
def test_the_instrument_of_another_projects_experiment_loads(tmp_path, project):
    file = _experiment_file(project)
    receiver = _receiver(project is TOF)
    receiver.load_instrument_file(str(file))
    stated = _numbers(file.read_text(encoding='utf-8'))
    assert len(stated) >= 7
    loaded = _numbers(_instrument(receiver, tmp_path / 'loaded'))
    assert {tag: loaded.get(tag) for tag in stated} == stated


def test_combined_widths_are_said_to_include_the_sample(tmp_path):
    combined = _receiver(False)
    combined.load_instrument_file(str(_experiment_file(CW)))
    assert combined.instrument_file_note == NOTE.format('hrpt.edi')
    # An instrument file names no sample, and separate widths leave the sample's part behind.
    own = tmp_path / 'mine.edi'
    combined.save_instrument_file(str(own))
    receiver = _receiver(False)
    receiver.load_instrument_file(str(own))
    assert receiver.instrument_file_note is None
    separate = tmp_path / 'separate.edi'
    text = _experiment_file(CW).read_text(encoding='utf-8')
    separate.write_text(
        f'{text}\nloop_\n_microstructure.structure_id\n_microstructure.strain_lorentz\n'
        'lbco 0.03\n',
        encoding='utf-8',
    )
    receiver.load_instrument_file(str(separate))
    assert receiver.instrument_file_note is None
    assert list(receiver.microstructure) == []


def test_a_projects_corrections_are_added_to_the_instrument(tmp_path):
    file = tmp_path / 'experiment.edi'
    text = _experiment_file(TOF).read_text(encoding='utf-8')
    file.write_text(f'{text}\n{CORRECTION} 17\n', encoding='utf-8')
    receiver = _receiver(True)
    receiver.load_instrument_file(str(file))
    stated = float(
        re.search(r'^_instrument\.calib_d_to_tof_linear +([^\s(]+)', text, re.MULTILINE).group(1)
    )
    assert receiver.instrument.calib_d_to_tof_linear.value == pytest.approx(stated + 17)


@pytest.mark.parametrize(
    'source',
    [
        CW / 'project.edi',
        CW / 'analysis/analysis.edi',
        next(iter(sorted((CW / 'structures').glob('*.edi')))),
        _experiment_file(CRYSTAL),
    ],
    ids=['project', 'analysis', 'structure', 'crystal'],
)
def test_a_file_without_an_instrument_is_named(source):
    receiver = _receiver(False)
    with pytest.raises(native.ERRORS, match='has no instrument to load'):
        receiver.load_instrument_file(str(source))
    assert not receiver.instrument_file


def test_a_projects_file_is_not_replaced_by_an_instrument(tmp_path):
    copy = tmp_path / 'project'
    shutil.copytree(CW, copy)
    file = _experiment_file(copy)
    before = file.read_bytes()
    with pytest.raises(native.ERRORS, match='is not an instrument file, so it is not replaced'):
        _experiment(copy).save_instrument_file(str(file))
    assert file.read_bytes() == before
    own = tmp_path / 'mine.edi'
    for _ in range(2):
        _experiment(copy).save_instrument_file(str(own))


@pytest.mark.parametrize('program', ['python', 'compiled'])
def test_a_note_the_output_cannot_write_does_not_fail_the_load(tmp_path, program):
    copy = tmp_path / 'project'
    shutil.copytree(XRAY, copy)
    # The note on a MAUD file names 2θ, a sign that Windows' cp1252 does not have.
    source = ROOT / 'tests/fixtures/maud_asymmetry/default.par'
    command = [sys.executable, '-m', 'edi'] if program == 'python' else [_cli()]
    done = subprocess.run(
        [*command, 'instrument', 'load', str(copy), 'standard', str(source)],
        check=False,
        capture_output=True,
        env=os.environ | {'PYTHONUTF8': '0', 'PYTHONIOENCODING': 'cp1252'},
        timeout=60,
    )
    assert done.returncode == 0, done.stderr
    assert b'MAUD asymmetry' in done.stderr
    assert b'MAUD asymmetry' not in done.stdout
    loaded = edi.Project.load(str(copy)).experiments['standard']
    assert loaded.instrument_file == 'default.par'
    assert 'θ' in loaded.instrument_file_note


@pytest.mark.parametrize('program', ['python', 'compiled'])
def test_the_command_line_writes_and_reads_it(tmp_path, program):
    copy = tmp_path / 'project'
    shutil.copytree(CW, copy)
    name = _experiment(copy).name
    own = tmp_path / 'mine.edi'
    command = [sys.executable, '-m', 'edi'] if program == 'python' else [_cli()]
    for action in ('save', 'load'):
        done = subprocess.run(
            [*command, 'instrument', action, str(copy), name, str(own)],
            check=False,
            capture_output=True,
            text=True,
            timeout=60,
        )
        assert done.returncode == 0, done.stderr
        assert 'broadening' not in done.stderr
    source = tmp_path / 'other.edi'
    shutil.copy(_experiment_file(FITTED), source)
    done = subprocess.run(
        [*command, 'instrument', 'load', str(copy), name, str(source)],
        check=False,
        capture_output=True,
        text=True,
        timeout=60,
    )
    assert done.returncode == 0, done.stderr
    assert NOTE.format('other.edi') in done.stderr.splitlines()
    assert _experiment(copy).instrument_file == 'other.edi'
