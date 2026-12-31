"""Instrument admission through Python and the paired FullProf importer."""

from __future__ import annotations

import shutil

import edi
import gemmi
import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_decode_boundary as decode
from tests.fixtures import instrument_source_banks as witness


@pytest.mark.parametrize('case', [*witness.CASES, *decode.CASES], ids=lambda case: case.name)
def test_python_chosen_instrument_source(tmp_path, case):
    witness.stage(tmp_path, case)
    before, after = tmp_path / 'before', tmp_path / 'after'
    file = witness.source_path(tmp_path, case)
    disk_before = native.disk_snapshot(before), native.file_snapshot(file)
    live = edi.Project.load(before)
    accepted, error = True, ''
    try:
        live.experiments['bank'].load_instrument_file(str(file), case.bank)
    except native.ERRORS as refusal:
        accepted, error = False, str(refusal)
    assert (native.disk_snapshot(before), native.file_snapshot(file)) == disk_before, (
        'The Python file admission must leave the saved project and input file untouched.'
    )
    if case.diagnostic:
        witness.assert_refused(case, tmp_path, accepted, error)
    live.calculate()
    live.save_as(after)
    if case.diagnostic:
        witness.assert_refused(case, tmp_path, accepted, error, after)
    else:
        witness.assert_replaced(case, tmp_path, accepted, error, after)


def test_paired_fullprof_crossover_keeps_both_pcr_zeros(tmp_path):
    source = witness.FULLPROF / 'res6-file'
    shutil.copyfile(source / 'jason_gppd.irf', tmp_path / 'jason_gppd.irf')
    document = (source / 'case.pcr').read_text()
    document = document.replace('0.00000 0 7478.33200', '13.25000 0 7478.33200', 1)
    document = document.replace(
        '     0.00000  0.00000     0.00000     0.00000     0.00000',
        '     -7.625  0.00000     0.00000     0.00000     0.00000',
        1,
    )
    document = document.replace('13.25000 0 ', '13.25000 11 ', 1).replace(
        '\n0 0 0 0 0\n', '\n21 0 0 0 0\n', 1
    )
    document = document.replace('0    !Number of ', '2    !Number of ', 1)
    (tmp_path / 'case.pcr').write_text(document)
    (tmp_path / 'case.dat').write_text(''.join(f'{x} 100 10\n' for x in range(5500, 20501, 5)))
    project = edi.Project.load(tmp_path / 'case.pcr')
    bank = project.experiments[0]
    assert bank.instrument.calib_d_to_tof_offset.value == 13.25, (
        'The paired Res=6 file must preserve the PCR epithermal zero.'
    )
    assert bank.instrument.calib_d_to_tof_offset.free, (
        'The PCR epithermal zero retains its free flag beside the instrument file.'
    )
    result = tmp_path / 'saved'
    project.save_as(result)
    (experiment,) = (result / 'experiments').glob('*.edi')
    block = gemmi.cif.read_file(str(experiment)).sole_block()
    saved = witness.token(block, witness.THERMAL)
    assert witness.numeric(saved) == -7.625 and saved.endswith('()'), (
        'The paired Res=6 file must preserve the PCR thermal zero and its free state.'
    )


def test_paired_fullprof_cw_keeps_all_pcr_line_shifts(tmp_path):
    source = witness.FULLPROF / 'cw-1'
    shutil.copyfile(source / 'lab6.irf', tmp_path / 'lab6.irf')
    raw = (source / 'case.pcr').read_text()
    raw = raw.replace('0.02028 0 0.00000 0 0.00000 0', '0.125 0 0.19 11 -0.065 21', 1)
    # Ilo 3, a synchrotron: there FullProf's SyCos moves a line by cos 2θ, as edi's displacement.
    job = '0 7 1 0 0 0 1 0 0 {} 0 1 0 0 0 0 0 0 0\n'
    assert raw.count(job.format(0)) == 1, 'The case has one job line, with Ilo 0'
    raw = raw.replace(job.format(0), job.format(3))
    (tmp_path / 'case.pcr').write_text(raw.replace('0    !Number of ', '2    !Number of ', 1))
    (tmp_path / 'case.dat').write_text(
        ''.join(f'{index / 50:g} 100 10\n' for index in range(1200, 6001))
    )
    project = edi.Project.load(tmp_path / 'case.pcr')
    instrument = project.experiments[0].instrument
    expected = (
        (native.CW_ZERO, 0.125, False),
        (witness.DISPLACEMENT, 0.19, True),
        (witness.TRANSPARENCY, -0.065, True),
    )
    for tag, value, free in expected:
        parameter = getattr(instrument, tag.split('.')[1])
        assert (parameter.value, parameter.free) == (value, free), (
            f'Paired FullProf CW must preserve the PCR value and free state for {tag}.'
        )


@pytest.mark.parametrize('table', decode.NATIVE_TABLES, ids=lambda table: table.name)
def test_python_native_table_requires_all_columns(tmp_path, table):
    target = tmp_path / 'candidate'
    decode.stage_native_table(target, table)
    original = native.disk_snapshot(target)
    accepted, error = True, ''
    try:
        edi.Project.load(target)
    except native.ERRORS as refusal:
        accepted, error = False, str(refusal)
    assert native.disk_snapshot(target) == original, (
        'Reading a malformed table must leave the complete native project intact.'
    )
    decode.assert_native_refusal(table, accepted, error, target)
