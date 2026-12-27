# SPDX-License-Identifier: BSD-3-Clause
"""What saving an instrument under a name already in use may replace (ADR-0129)."""

import shutil
import subprocess
import sys

import edi
import gemmi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native

SURFACES = ['python', 'module', 'compiled']
KEPT = 'is not an instrument file, so it is not replaced'
OLDER = {native.WAVELENGTH: 1.888, native.WIDTH: 0.222}


def save(surface, folder, target):
    """Save the project's instrument to the target and return the refusal, None when it saves."""
    if surface == 'python':
        try:
            edi.Project.load(folder).experiment.save_instrument_file(str(target))
        except native.ERRORS as error:
            return str(error)
        return None
    arguments = ['instrument', 'save', str(folder), 'bank', str(target)]
    if surface == 'compiled':
        done = proof.cli(*arguments)
    else:
        done = subprocess.run(
            [sys.executable, '-m', 'edi', *arguments],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
    return None if done.returncode == 0 else done.stderr


@pytest.fixture(scope='module')
def projects(tmp_path_factory):
    """The project whose instrument is saved, and another one with a file of every kind."""
    root = tmp_path_factory.mktemp('instrument-replacement')
    source = native.make_project(native.cif_text(native.CW_LAW, {}), tof=False)
    source.save_as(root / 'source')
    other = native.make_project(native.cif_text(native.CW_LAW | OLDER, {}), tof=False)
    for name, form in [('empty', 'powder'), ('crystal', 'single crystal')]:
        added = edi.ExperimentFactory.from_scratch(
            name=name,
            sample_form=form,
            beam_mode='constant wavelength',
            radiation_probe='neutron',
        )
        added.instrument.setup_wavelength = 1.555
        other.experiments.add(added)
    other.save_as(root / 'other')
    return root


@pytest.fixture
def work(projects, tmp_path):
    shutil.copytree(projects, tmp_path / 'work')
    return tmp_path / 'work'


def other_files(folder):
    experiments = folder / 'other/experiments'
    (structure,) = (folder / 'other/structures').glob('*.edi')
    notes = folder / 'notes.edi'
    notes.write_text('Sample changed at 14:20, standard back in the beam.\n', encoding='utf-8')
    binary = folder / 'binary.edi'
    binary.write_bytes(bytes(range(256)))
    fullprof = proof.write_cw_irf(folder / 'fullprof.edi')
    return {
        'project': folder / 'other/project.edi',
        'analysis': folder / 'other/analysis/analysis.edi',
        'structure': structure,
        'experiment': experiments / 'bank.edi',
        'experiment-without-data': experiments / 'empty.edi',
        'single-crystal': experiments / 'crystal.edi',
        'notes': notes,
        'binary': binary,
        'other-program': fullprof,
    }


@pytest.mark.parametrize('surface', SURFACES)
@pytest.mark.parametrize(
    'kind',
    [
        'project',
        'analysis',
        'structure',
        'experiment',
        'experiment-without-data',
        'single-crystal',
        'notes',
        'binary',
        'other-program',
    ],
)
def test_an_instrument_never_replaces_another_file(work, kind, surface):
    target = other_files(work)[kind]
    before = native.disk_snapshot(work)
    refusal = save(surface, work / 'source', target)
    assert refusal is not None, f'Saving an instrument over a {kind} file must be refused'
    assert KEPT in refusal and target.name in refusal, (
        f'The refusal names the file and says that it stays: {refusal}'
    )
    assert native.disk_snapshot(work) == before, (
        'A refused save changes no file and leaves none behind'
    )


@pytest.mark.parametrize('spelling', ['link', 'upper-case-ending'])
def test_another_name_of_an_experiment_does_not_let_it_be_replaced(work, spelling):
    experiment = work / 'other/experiments/bank.edi'
    if spelling == 'link':
        target = work / 'mine.edi'
        try:
            target.symlink_to(experiment)
        except OSError as error:
            pytest.skip(f'This system makes no links here: {error}')
    else:
        target = experiment = experiment.rename(work / 'BANK.EDI')
    before = experiment.read_bytes()
    refusal = save('python', work / 'source', target)
    assert refusal is not None and KEPT in refusal, (
        f'An experiment is recognised under its other name too: {refusal}'
    )
    assert experiment.read_bytes() == before, 'The experiment keeps its text'


@pytest.mark.parametrize('surface', SURFACES)
@pytest.mark.parametrize('older', ['same-kind', 'time-of-flight', 'written-by-hand'])
def test_an_instrument_replaces_an_older_instrument_file(work, older, surface):
    target = work / 'mine.edi'
    if older == 'written-by-hand':
        target.write_text(native.cif_text(native.CW_LAW | OLDER, {}), encoding='utf-8')
    else:
        tof = older == 'time-of-flight'
        fields = native.TOF_LAW if tof else native.CW_LAW | OLDER
        bank = native.make_project(native.cif_text(fields, {}), tof=tof).experiment
        bank.save_instrument_file(str(target))
    before = target.read_text(encoding='utf-8')
    assert save(surface, work / 'source', target) is None, (
        'An older instrument file is replaced without another name'
    )
    text = target.read_text(encoding='utf-8')
    assert text != before, 'The older instrument is gone'
    block = gemmi.cif.read_string(text).sole_block()
    proof.assert_values(block, native.CW_LAW)
    assert block.find_value(native.DIFC) is None, 'Nothing of the older instrument stays'


@pytest.mark.parametrize('surface', SURFACES)
def test_an_old_cif_instrument_file_is_read_and_not_overwritten(work, surface):
    old = work / 'old.cif'
    old.write_text(native.cif_text(native.CW_LAW | OLDER, {}), encoding='utf-8')
    before = old.read_bytes()
    refusal = save(surface, work / 'source', old)
    assert refusal is not None and '.edi' in refusal, (
        f'A save under the old ending is refused and names the new one: {refusal}'
    )
    assert old.read_bytes() == before, 'The old file keeps its text'
    receiver = edi.Project.load(work / 'source').experiment
    receiver.load_instrument_file(str(old))
    assert receiver.instrument.setup_wavelength.value == pytest.approx(OLDER[native.WAVELENGTH]), (
        'The old file still gives its wavelength'
    )
    assert receiver.instrument_profile.broad_gauss_w.value == pytest.approx(OLDER[native.WIDTH]), (
        'The old file still gives its width'
    )
