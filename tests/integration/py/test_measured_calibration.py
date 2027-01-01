"""Calibration writers must preserve an admissible X-ray pair and supplied state."""

import re
import shutil
from pathlib import Path
from zipfile import ZipFile

import edi
import pytest


def new_bank(name='bank', *, beam='constant wavelength', probe='xray'):
    return edi.ExperimentFactory.from_scratch(
        name=name, sample_form='powder', beam_mode=beam, radiation_probe=probe
    )


@pytest.mark.parametrize('route', ['number', 'parameter', 'nested-owned', 'nested-detached'])
def test_positive_ratio_needs_second_wavelength(route):
    experiment = new_bank()
    project = edi.Project()
    if route == 'nested-owned':
        project.experiments.add(experiment)
        instrument = project.experiments['bank'].instrument
    else:
        instrument = experiment.instrument

    def assign():
        if route.startswith('nested'):
            instrument.setup_wavelength_2_to_1_ratio.value = 0.5
        elif route == 'parameter':
            instrument.setup_wavelength_2_to_1_ratio = edi.Parameter(0.5)
        else:
            instrument.setup_wavelength_2_to_1_ratio = 0.5

    with pytest.raises(ValueError, match='second wavelength'):
        assign()
    assert instrument.setup_wavelength_2_to_1_ratio.value == 0, 'Refusal preserves the zero ratio'
    instrument.setup_wavelength_2 = 1.5444
    assign()
    assert instrument.setup_wavelength_2_to_1_ratio.value == 0.5, (
        'The same write accepts a complete pair'
    )

    if route == 'nested-detached':
        standalone_wavelength = instrument.setup_wavelength_2
        with pytest.raises(ValueError, match='second wavelength'):
            standalone_wavelength.value = 0
        assert standalone_wavelength.value == 1.5444, (
            'The same detached handle preserves the active line'
        )
        instrument.setup_wavelength_2_to_1_ratio.value = 0
        standalone_wavelength.value = 0
        assert standalone_wavelength.value == 0, 'The detached scalar writer accepts a single line'


@pytest.mark.parametrize('value', [None, 0, edi.Parameter(0)], ids=['none', 'number', 'parameter'])
def test_optional_second_wavelength_cannot_clear_an_active_line(value):
    experiment = new_bank()
    instrument = experiment.instrument
    instrument.setup_wavelength_2 = 1.5444
    instrument.setup_wavelength_2_to_1_ratio = 0.5
    with pytest.raises(ValueError, match='second wavelength'):
        instrument.setup_wavelength_2 = value
    assert instrument.setup_wavelength_2.value == 1.5444, 'Refusal keeps the existing second line'
    instrument.setup_wavelength_2_to_1_ratio = None
    instrument.setup_wavelength_2 = value
    second = instrument.setup_wavelength_2
    assert second is None if value is None else second.value == 0, (
        'With the ratio cleared, the second line can be removed or set to zero'
    )


@pytest.mark.parametrize(
    ('beam', 'field', 'value'),
    [
        ('constant wavelength', 'setup_wavelength', 1.528),
        ('time-of-flight', 'calib_d_to_tof_linear', 7511.25),
    ],
)
@pytest.mark.parametrize('route', ['number', 'parameter', 'nested'])
def test_calibration_writers_mark_values_supplied(beam, field, value, route):
    project = edi.Project()
    project.experiments.add(new_bank(beam=beam, probe='neutron'))
    experiment = project.experiments['bank']

    def essential():
        return next(row for row in experiment.essential_values() if row['item'].endswith(field))

    assert not essential()['known'], 'An initial calibration value is unsupplied'
    if route == 'nested':
        getattr(experiment.instrument, field).value = value
    elif route == 'parameter':
        setattr(experiment.instrument, field, edi.Parameter(value))
    else:
        setattr(experiment.instrument, field, value)
    assert essential()['known'] and essential()['value'] == value, (
        'A calibration edit leaves the input supplied at the assigned value'
    )


def test_shared_ratio_checks_each_members_second_wavelength():
    project = edi.Project()
    project.experiments.clear()
    for name in ('bank', 'other'):
        project.experiments.add(new_bank(name))
        project.experiments[name].instrument.setup_wavelength = 1.5406
    project.analysis.fitting_mode = 'joint'
    first, other = (project.experiments[name].instrument for name in ('bank', 'other'))
    first.setup_wavelength_2 = 1.5444
    first.setup_wavelength_2_to_1_ratio.shared = True
    assert other.setup_wavelength_2_to_1_ratio.shared, 'Both ratios are in the same bound group'
    with pytest.raises(ValueError, match='second wavelength'):
        first.setup_wavelength_2_to_1_ratio.value = 0.5
    assert [
        first.setup_wavelength_2_to_1_ratio.value,
        other.setup_wavelength_2_to_1_ratio.value,
    ] == [
        0,
        0,
    ], 'A follower refusal prevents a partial ratio write'
    other.setup_wavelength_2 = 1.545
    first.setup_wavelength_2_to_1_ratio.value = 0.5
    assert other.setup_wavelength_2_to_1_ratio.value == 0.5, (
        'The admissible write reaches the follower'
    )


CLI = Path(__file__).resolve().parents[3] / 'tests/fixtures/projects'


@pytest.mark.parametrize(
    ('example', 'document', 'field', 'start'),
    [
        ('pd-neut-cwl_cosio-d20_2k', 'd20.edi', 'setup_wavelength', 1.0),
        ('pd-neut-tof_si-sepd_start-5', 'sepd.edi', 'calib_d_to_tof_linear', 7000.0),
        ('sc-neut-cwl_tb2ti2o7-heidi_basic', 'heidi.edi', 'setup_wavelength', 1.0),
    ],
)
def test_archive_keeps_a_confirmed_calibration_at_its_start(
    tmp_path, example, document, field, start
):
    root = tmp_path / 'input'
    shutil.copytree(CLI / example / 'project', root)
    exp_path = root / 'experiments' / document
    tag = '_instrument.' + field
    token = re.compile(r'^' + re.escape(tag) + r'\s+(\S+)', re.MULTILINE)
    original = exp_path.read_text(encoding='utf-8')
    patched, count = token.subn(tag + ' ?', original)
    assert count == 1, 'The independent project holds exactly one calibration item'
    exp_path.write_text(patched, encoding='utf-8')
    project = edi.Project.load(root)
    experiment = project.experiment

    def archive_token(name):
        folder = tmp_path / name
        archive = tmp_path / (name + '.zip')
        project.save_as(folder)
        project.export_zip(archive)
        with ZipFile(archive) as packed:
            archived = packed.read('experiments/' + document).decode()
        match = token.search(archived)
        assert match is not None, 'The selected calibration is present in the archive document'
        return match[1]

    assert archive_token('untouched') == '?', (
        'An untouched calibration stays unknown in the archive'
    )
    parameter = getattr(experiment.instrument, field)
    parameter.value = start * 1.1
    parameter.value = start
    assert float(archive_token('supplied').split('(')[0]) == start, (
        'The archive carries the explicitly supplied start value as a number'
    )
    reopened = edi.Project.load(tmp_path / 'supplied.zip')
    value = next(
        row for row in reopened.experiment.essential_values() if row['item'].endswith(field)
    )
    assert value['known'] and value['value'] == start, (
        'The archive reopens with supplied calibration'
    )


def test_shared_start_write_marks_the_other_calibration_supplied(tmp_path):
    root = tmp_path / 'input'
    shutil.copytree(CLI / 'pd-neut-tof_si-sepd_start-5/project', root)
    bank = root / 'experiments/sepd.edi'
    unknown = re.sub(
        r'(?m)^_instrument\.calib_d_to_tof_linear .+$',
        '_instrument.calib_d_to_tof_linear ?',
        bank.read_text(encoding='utf-8'),
    )
    bank.write_text(unknown, encoding='utf-8')
    (root / 'experiments/peer.edi').write_text(
        re.sub(r'^data_\S+', 'data_peer', unknown, count=1), encoding='utf-8'
    )
    project = edi.Project.load(root)
    project.analysis.fitting_mode = 'joint'
    peer, bank = (project.experiments[name] for name in ('peer', 'sepd'))

    def difc(experiment):
        return next(
            row for row in experiment.essential_values() if row['item'].endswith('_linear')
        )

    assert all(not difc(experiment)['known'] for experiment in (peer, bank)), (
        'Both files independently declare their calibration unknown'
    )
    peer.instrument.calib_d_to_tof_linear.shared = True
    assert bank.instrument.calib_d_to_tof_linear.shared, (
        'The public writer reaches both experiments'
    )
    assert not difc(peer)['known'], 'The opposite member still has an unconfirmed factory value'
    bank.instrument.calib_d_to_tof_linear.value = 7000
    assert all(difc(experiment)['known'] for experiment in (peer, bank)), (
        'Confirmation of the held number marks every affected experiment supplied'
    )
    saved = tmp_path / 'confirmed'
    project.save_as(saved)
    reopened = edi.Project.load(saved)
    assert all(difc(reopened.experiments[name])['known'] for name in ('peer', 'sepd')), (
        'Both confirmations survive reopening the saved project'
    )
