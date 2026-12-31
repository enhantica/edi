# SPDX-License-Identifier: BSD-3-Clause
"""Records of an exported FullProf project, against the rules of its file format."""

import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import numpy as np
import pytest
from fixtures import instrument_cif_source as native

_SINGLE = Path(__file__).parent / 'fixtures/single_crystal/fullprof'
_CW = _SINGLE / 'sc-neut-cwl_tbti_basic/tbti.pcr'
_TOF = _SINGLE / 'sc-neut-tof_taurine_basic/taurine.pcr'


def _export(source, output, *options):
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    cli = cli if cli.is_file() else cli.with_suffix('.exe')
    return subprocess.run(
        [cli, 'export-fullprof', source, output, *options],
        check=False,
        capture_output=True,
        text=True,
        timeout=20,
    )


def _records(output, name):
    return (output / name).read_text(encoding='utf-8').splitlines()


def _after(lines, heading):
    """The index of the line that follows a heading; blanks in the heading do not count."""
    wanted = heading.split()
    return next(i for i, line in enumerate(lines) if line[1:].split()[: len(wanted)] == wanted) + 1


def _crystal(tmp_path, rows):
    """Tb2Ti2O7 with a free first scale, a second scale and extinction beside its reflections."""
    lines = _CW.read_text(encoding='utf-8').splitlines()
    count = next(i for i, line in enumerate(lines) if 'Number of refined parameters' in line)
    lines[count] = '1 !Number of refined parameters'
    scales = _after(lines, 'Sc1 Sc2')
    lines[scales : scales + 2] = ['3.653 2.5 0 0 0 0', '11 0 0 0 0 0']
    lines[_after(lines, 'Ext1 Ext2')] = '0.25 0 0 0 0 0 0 1'
    source = tmp_path / 'tbti.pcr'
    source.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    header = ['two datasets', '(3i4,2f12.4,i4)', '0.793 0 0']
    source.with_suffix('.int').write_text('\n'.join([*header, *rows]) + '\n', encoding='utf-8')
    return source


_ROWS = ['1 1 1 194.5677 2.3253 1', '2 2 0 22.6319 1.1233 1', '1 1 1 190.5 2.5 2']


def test_single_crystal_reflections_fill_the_columns_of_their_format(tmp_path):
    output = tmp_path / 'output'
    result = _export(_crystal(tmp_path, _ROWS), output)
    assert result.returncode == 0, result.stderr
    lines = _records(output, 'project.int')
    assert lines[1].startswith('(3i4,2f20.8,i4')
    assert float(lines[2].split()[0]) == pytest.approx(0.793)
    # 3i4, 2f20.8 and i4: three indices, the intensity, its uncertainty and the dataset number.
    assert lines[3:] == [
        '   1   1   1' + '194.56770000'.rjust(20) + '2.32530000'.rjust(20) + '   1',
        '   2   2   0' + '22.63190000'.rjust(20) + '1.12330000'.rjust(20) + '   1',
        '   1   1   1' + '190.50000000'.rjust(20) + '2.50000000'.rjust(20) + '   2',
    ]


def test_single_crystal_sections_keep_their_order_and_values(tmp_path):
    output = tmp_path / 'output'
    result = _export(_crystal(tmp_path, _ROWS), output)
    assert result.returncode == 0, result.stderr
    lines = _records(output, 'project.pcr')
    # The order FullProf reads, as in the control file of the fixture.
    sections = [
        _after(lines, heading)
        for heading in (
            'Job Npr Nph',
            'Ipr Ppl Ioc',
            'NCY Eps',
            'Nat Dis Ang',
            'Jvi Jdi',
            'Atom Typ',
            'Sc1 Sc2',
            'Ext1 Ext2',
            'a b c',
            'x-Lambda/2',
            '2Th1/TOF1',
        )
    ]
    assert sections == sorted(sections)
    count = next(line for line in lines if 'Number of refined parameters' in line)
    assert count.split()[0] == '1'

    def numbers(heading, offset=0):
        return [float(field) for field in lines[_after(lines, heading) + offset].split()]

    assert numbers('Sc1 Sc2') == pytest.approx([3.653, 2.5, 0, 0, 0, 0])
    # A codeword is ten times the parameter's number plus its multiplier: the first one is 11.
    assert numbers('Sc1 Sc2', 1) == pytest.approx([11, 0, 0, 0, 0, 0])
    assert numbers('Ext1 Ext2') == pytest.approx([0.25, 0, 0, 0, 0, 0, 0, 1])
    assert numbers('Ext1 Ext2', 1) == [0] * 7
    assert numbers('a b c') == pytest.approx([10.13] * 3 + [90] * 3)


def test_single_crystal_time_of_flight_rows_carry_their_wavelength(tmp_path):
    source = tmp_path / 'taurine.pcr'
    source.write_bytes(_TOF.read_bytes())
    source.with_suffix('.int').write_text(
        'nuclear index\n(3i4,2f12.4,i4,4f12.4)\n0 0 0\n-4 10 -3 0.1 0.37 1 1.1004 84.6734 0 0\n',
        encoding='utf-8',
    )
    output = tmp_path / 'output'
    result = _export(source, output)
    assert result.returncode == 0, result.stderr
    lines = _records(output, 'project.int')
    assert lines[1] == '(3i4,2f20.8,i4,4f16.8)'
    assert lines[3:] == [
        '  -4  10  -3'
        + '0.10000000'.rjust(20)
        + '0.37000000'.rjust(20)
        + '   1'
        + '1.10040000'.rjust(16)
        + '0.00000000'.rjust(16) * 3
    ]
    # The weight, the threshold and the time-of-flight job type of the source's own line.
    pcr = _records(output, 'project.pcr')
    options = [float(field) for field in pcr[_after(pcr, 'Jvi Jdi')].split()]
    assert options == [0, 0, 0, 0, 0, 0, 1, 1, 3, 0, -1, 0, 0, 0]


# The limits of these refusals and their messages are pins of today's output.
@pytest.mark.parametrize(
    ('change', 'message'),
    [
        ('intensity', 'exceeds the FullProf INT record precision or width'),
        ('weight', 'must share geometry, wavelength, weighting and extinction law'),
        ('extinction', 'share one extinction coefficient tensor'),
    ],
)
def test_single_crystal_export_refuses_what_its_files_cannot_hold(tmp_path, change, message):
    rows = [*_ROWS, '2 2 0 1000000000 2.5 2'] if change == 'intensity' else _ROWS
    project = edi.Project.load(str(_crystal(tmp_path, rows)))
    _, second = list(project.experiments)
    if change == 'weight':
        second.dataset_weight = 2
    elif change == 'extinction':
        second.extinction.coefficient.value = 0.5
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output)
    assert result.returncode != 0
    assert message in result.stderr
    assert not output.exists()


def _bank(name, *, measured):
    fields = native.CW_LAW | {
        '_scattering_source.xray_form_factor': 'it1992',
        '_scattering_source.xray_dispersion': 'sasaki1989',
        '_instrument.setup_polarization_coefficient': 0,
        native.RATIO: 0,
        native.SECOND: 0,
    }
    bank = edi.ExperimentFactory.from_cif_str(native.cif_text(fields, {}))
    bank.name = name
    bank.linked_structures.create(structure_id='phase', scale=1)
    two_theta = np.arange(54.0, 105.0, 0.125)
    counts = np.full(len(two_theta), 100.0) if measured else []
    errors = np.full(len(two_theta), 10.0) if measured else []
    bank.data = edi.PdCwlData(two_theta=two_theta, intensity_meas=counts, intensity_meas_su=errors)
    return bank


def _powder(*banks):
    project = edi.Project(name='records')
    project.structures.add_from_cif_str(native.PHASE)
    for bank in banks:
        project.experiments.add(bank)
    return project


# FullProf rounds a limit down to a channel, so the lower limit is written half a step (0.0625)
# above the first excluded channel, and for measured data the upper one half a step above the last.
@pytest.mark.parametrize(
    ('measured', 'limits'), [(False, [60.0625, 61]), (True, [60.0625, 61.0625])]
)
def test_excluded_region_limits_fall_between_the_channels(tmp_path, measured, limits):
    bank = _bank('bank', measured=measured)
    bank.excluded_regions = [(60, 61)]
    start, output = tmp_path / 'start', tmp_path / 'output'
    _powder(bank).save_as(str(start))
    result = _export(start, output, '--fixed')
    assert result.returncode == 0, result.stderr
    lines = _records(output, 'project.pcr')
    row = lines[_after(lines, 'Excluded regions')]
    assert [float(field) for field in row.split()] == pytest.approx(limits)


def test_resolution_files_of_one_name_get_a_file_each(tmp_path):
    banks = [_bank(name, measured=False) for name in ('first', 'second')]
    for folder, bank in zip(('a', 'b'), banks, strict=True):
        source = tmp_path / folder / 'bank.irf'
        source.parent.mkdir()
        source.write_text(
            '! IRESO=1\nPROF 7 0 0 0\n0.012 0.001 0.028 0.02 0.014 0.031\nWAVE 1.04 1.12 0\n',
            encoding='utf-8',
        )
        bank.load_instrument_file(str(source))
    start, output = tmp_path / 'start', tmp_path / 'output'
    _powder(*banks).save_as(str(start))
    result = _export(start, output, '--fixed')
    assert result.returncode == 0, result.stderr
    # The first keeps its name and the second, which would replace it, takes its pattern's number.
    names = ['bank.irf', 'pattern_2.irf']
    assert sorted(path.name for path in output.glob('*.irf')) == names
    lines = _records(output, 'project.pcr')
    assert [line for line in lines if line.endswith('.irf')] == names
