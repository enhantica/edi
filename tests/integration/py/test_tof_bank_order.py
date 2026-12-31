# SPDX-License-Identifier: BSD-3-Clause
"""Fresh TOF bank ordering and the cases where an established order is retained."""

from pathlib import Path

import edi
import pytest

from tests.fixtures.bank_order.project import PHASE, SCHEMA, block, inline

TOF = 'time-of-flight'
CW = 'constant wavelength'
FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures' / 'bank_order'
KINDS = {'radiation_probe': 'neutron', 'scattering_type': 'bragg'}
GSAS_BIN_WIDTH = 25
GSAS_LEFT_EDGES = [2000, 2025, 2050]
GSAS_UNCERTAINTIES = [2, 3, 4]


def gsas_counts(number):
    return [100 + number, 120 + number, 140 + number]


def gsas(path, banks):
    text = 'Authored detector banks\n'
    for number, angle, difc in banks:
        if angle is not None:
            text += f'# Total flight path 16.25m, tth {angle}deg, DIFC {difc}\n'
        text += f'BANK {number} 3 3 CONS 2000 25 0 0 FXYE\n'
        text += ''.join(
            f'{x} {count} {su}\n'
            for x, count, su in zip(
                GSAS_LEFT_EDGES, gsas_counts(number), GSAS_UNCERTAINTIES, strict=True
            )
        )
    path.write_text(text, encoding='ascii')
    return path


def load_banks(path, beam_mode=TOF):
    return edi.ExperimentFactory.banks_from_data_path(
        name='powder', data_path=path, beam_mode=beam_mode, **KINDS
    )


def bank_names(banks):
    return [bank.name for bank in banks]


def angle(bank):
    return bank.instrument.setup_twotheta_bank.value


@pytest.mark.parametrize(
    ('authored', 'expected'),
    [
        ([(10, 55, 5300), (7, 150, 3200), (2, 95, 4600)], [7, 2, 10]),
        ([(7, 55, 5300), (10, 150, 3200), (2, 150, 4600)], [10, 2, 7]),
        ([(2, 150, 4600), (10, 150, 3200), (7, 55, 5300)], [2, 10, 7]),
        ([(10, None, None), (2, None, None)], [2, 10]),
    ],
    ids=['measured-angle', 'equal-angle-10-first', 'equal-angle-2-first', 'natural-name'],
)
def test_fresh_gsas_banks_follow_their_measurement_metadata(tmp_path, authored, expected):
    banks = load_banks(gsas(tmp_path / 'record.gsa', authored))
    by_name = {bank.name: bank for bank in banks}
    for number, degrees, difc in authored:
        bank = by_name[f'powder_bank{number}']
        measured = (
            list(bank.data.axis()),
            list(bank.data.intensity_meas),
            list(bank.data.intensity_meas_su),
        )
        # FXYE supplies counts per bin. The TOF pattern stores counts and s.u. per microsecond.
        assert measured == (
            [edge + GSAS_BIN_WIDTH / 2 for edge in GSAS_LEFT_EDGES],
            [count / GSAS_BIN_WIDTH for count in gsas_counts(number)],
            [su / GSAS_BIN_WIDTH for su in GSAS_UNCERTAINTIES],
        ), 'Each detector keeps its positions and bin-normalized counts and uncertainties'
        if degrees is not None:
            assert (angle(bank), bank.instrument.calib_d_to_tof_linear.value) == (degrees, difc), (
                'The measured angle and DIFC stay with the bank that supplied them'
            )
    assert bank_names(banks) == [f'powder_bank{number}' for number in expected], (
        'A new TOF measurement sorts descending angles, keeps equal angles stable, '
        'and orders uncalibrated names numerically'
    )


def test_fresh_constant_wavelength_banks_keep_the_file_order(tmp_path):
    banks = load_banks(gsas(tmp_path / 'constant.gsa', [(10, 50, 4000), (2, 145, 4100)]), CW)
    assert bank_names(banks) == ['powder_bank10', 'powder_bank2'], (
        'Constant-wavelength detector banks keep the file order even when angles differ'
    )


@pytest.mark.parametrize(
    ('file', 'numbers', 'angles_or_difc'),
    [('angles.h5', [7, 10, 2], [150, 95, 55]), ('difc.h5', [10, 2, 7], [6600, 5300, 3200])],
    ids=['measured-angle', 'difc-without-angle'],
)
def test_fresh_nexus_banks_order_by_the_calibration_the_file_gives(file, numbers, angles_or_difc):
    banks = load_banks(FIXTURES / file)
    markers = [float(bank.data.intensity_meas[0]) for bank in banks]
    actual = [
        angle(bank) if file == 'angles.h5' else bank.instrument.calib_d_to_tof_linear.value
        for bank in banks
    ]
    assert dict(zip(markers, actual, strict=True)) == dict(
        zip([100 + n for n in numbers], angles_or_difc, strict=True)
    ), 'Each detector carries the calibration authored with its measured counts'
    assert markers == [100 + n for n in numbers], (
        'Detector intensity markers follow the descending measured angle or the descending DIFC'
    )


@pytest.mark.parametrize(
    ('file', 'order'),
    [('partial.h5', [110, 102, 103, 107]), ('partial-no-difc.h5', [102, 103, 107, 110])],
    ids=['all-difc', 'missing-difc'],
)
def test_nexus_start_angles_do_not_replace_missing_angles(file, order):
    banks = load_banks(FIXTURES / file)
    markers = [float(bank.data.intensity_meas[0]) for bank in banks]
    assert sorted(markers) == [102, 103, 107, 110], 'All four partially calibrated detectors load'
    calibration = dict(zip(markers, banks, strict=True))
    assert (
        [angle(calibration[mark]) for mark in (102, 107)],
        [calibration[mark].instrument.calib_d_to_tof_linear.value for mark in (103, 110)],
    ) == ([25, 61], [3200, 8100]), 'Each compared detector carries its authored calibration'
    assert markers == order, (
        'A missing angle makes the whole group use DIFC, or natural names if any DIFC is missing'
    )


A = 'det_bank10'
B = 'det_bank2'
MEASURED = [(2000, 110, 2), (2040, 130, 3), (2080, 121, 4)]


def document(path):
    texts = [
        block(A, 42, 6400, data=inline(MEASURED)),
        block(B, 151, 3200, data=inline([(2000, 102, 2), *MEASURED[1:]])),
    ]
    path.write_text('\n'.join(texts), encoding='ascii')
    return path


def assert_xye_heading_order(tmp_path, marked_line=None):
    blocks = []
    for name, heading, counts in (
        (B, 'tth 42deg, DIFC 25000', 102),
        (A, 'tth 152.911deg, DIFC 20752.1', 110),
    ):
        data = tmp_path / f'{name}.xye'
        header = f'# {heading}\n'
        first = f'2000 {counts} 2\n'
        tail = '2040 130 3\n2080 121 4\n'
        if name == A and marked_line == 'heading':
            header = '\ufeff' + header
        if name == A and marked_line == 'first-row':
            first = '\ufeff' + first
            tail = '# tth 20deg, DIFC 3000\n' + tail
        data.write_text(header + first + tail, encoding='utf-8')
        # The container has the same nominal instrument in both banks. Only
        # the two measured-file headings distinguish their detector angles.
        blocks.append(block(name, 90, 17000, data=f'_data_source.path {data.name}\n'))
    source = tmp_path / 'det.edi'
    source.write_text('\n'.join(blocks), encoding='ascii')
    project = edi.Project(name='new')
    project.experiments.add_from_edi_path(source)
    banks = project.experiments['det'].datasets[0].banks
    markers = {bank.name: list(bank.data.intensity_meas) for bank in banks}
    assert markers == {A: [110, 130, 121], B: [102, 130, 121]}, (
        'Both named banks keep all three independently authored observations'
    )
    assert bank_names(banks) == [A, B], (
        'The higher XYE heading angle goes first even though DIFC and names indicate the reverse'
    )
    assert {
        bank.name: (angle(bank), bank.instrument.calib_d_to_tof_linear.value) for bank in banks
    } == {
        A: (90, 17000),
        B: (90, 17000),
    }, 'The heading only sets order. Both instruments keep their declared angle and DIFC.'


def test_xye_headings_order_the_banks_of_one_fresh_measurement(tmp_path):
    assert_xye_heading_order(tmp_path)


@pytest.mark.parametrize('marked_line', ['heading', 'first-row'])
def test_xye_bank_order_and_points_survive_a_utf8_mark(tmp_path, marked_line):
    # The second comment in the first-row case is after a real measured point.
    # It must never displace the earlier heading, even when the point starts with a mark.
    assert_xye_heading_order(tmp_path, marked_line)


def test_first_import_of_one_grouped_measurement_orders_its_banks(tmp_path):
    path = document(tmp_path / 'det.edi')
    project = edi.Project(name='new')
    project.experiments.add_from_edi_path(path)
    experiment = project.experiments['det']
    banks = experiment.datasets[0].banks
    actual_angles = {bank.name: angle(bank) for bank in banks}
    assert actual_angles == {A: 42, B: 151}, 'Declared or header angles reach the matching bank'
    assert bank_names(banks) == [B, A], (
        'The first import sorts one TOF dataset by its known angles'
    )
    assert float(experiment.data.intensity_meas[0]) == 102, (
        'The experiment shows the measured observations of the first ordered bank'
    )


def test_instrument_file_supplies_the_angle_before_the_group_is_added(tmp_path):
    phase = tmp_path / 'silicon.edi'
    phase.write_text(PHASE, encoding='ascii')
    blocks = []
    for number, degrees, difc in ((2, 42, 6400), (10, 151, 3200)):
        name = f'det_bank{number}'
        data = tmp_path / f'{name}.xye'
        data.write_text(f'2000 {100 + number} 2\n2040 130 3\n2080 121 4\n', encoding='ascii')
        bank = edi.ExperimentFactory.from_data_path(
            name=name, data_path=data, beam_mode=TOF, sample_form='powder', **KINDS
        )
        instrument = tmp_path / f'{name}.prm'
        instrument.write_text(
            'INS   BANK  1\nINS   HTYPE   PNTR\nINS   FPATH1    95.0\n'
            f'INS  1 ICONS   {difc} 0 0\nINS  1BNKPAR     1.0      {degrees}.0\n'
            'INS  1PRCF      1    7   0.001000\n'
            'INS  1PRCF 1   0.31   0.16   0.23   0.1\nINS  1PRCF 2   26   3.5   5\n',
            encoding='ascii',
        )
        bank.load_instrument_file(str(instrument))
        assert (angle(bank), bank.instrument.calib_d_to_tof_linear.value) == (degrees, difc), (
            'The instrument file provides the geometry to this measured bank'
        )
        holder = edi.Project(name='stage')
        holder.structures.add_from_edi_path(phase)
        holder.experiments.add(bank)
        staged = tmp_path / name
        holder.save_as(staged)
        text = (staged / 'experiments' / f'{name}.edi').read_text(encoding='utf-8')
        head, body = text.split('\n', 1)
        blocks.append(f'{head}\n_edi.dataset_id pulse\n{body}')
    source = tmp_path / 'calibrated.edi'
    source.write_text('\n'.join(blocks), encoding='utf-8')
    project = edi.Project(name='new')
    project.experiments.add_from_edi_path(source)
    group = project.experiments['calibrated']
    assert {bank.name: angle(bank) for bank in group.datasets[0].banks} == {B: 42, A: 151}, (
        'A fresh group retains the two bank calibrations supplied by the instrument reader'
    )
    assert bank_names(group.datasets[0].banks) == [A, B], (
        'The instrument angle decides before either detector is placed in the new group'
    )
    assert float(group.data.intensity_meas[0]) == 110, (
        'The high-angle bank supplies the first trace'
    )


def test_saved_project_bank_positions_survive_edits_and_replacement(tmp_path):
    source = tmp_path / 'saved'
    (source / 'experiments').mkdir(parents=True)
    (source / 'project.edi').write_text(SCHEMA, encoding='ascii')
    (source / 'structures').mkdir()
    (source / 'structures/silicon.edi').write_text(PHASE, encoding='ascii')
    document(source / 'experiments/det.edi')
    project = edi.Project.load(source)
    group = project.experiments['det']
    assert bank_names(group.datasets[0].banks) == [A, B], (
        'Loading a saved project preserves its authored positions'
    )
    assert float(group.data.intensity_meas[0]) == 110, (
        'The saved group still shows its original first bank'
    )
    earlier = project.experiments[A]
    earlier.instrument.setup_twotheta_bank.value = 25
    assert bank_names(project.experiments['det'].datasets[0].banks) == [A, B], (
        'Typing an angle later changes the calibration without moving a bank'
    )
    replacement = tmp_path / 'replacement.xye'
    replacement.write_text(
        '# tth 20deg, DIFC 7000\n2010 77 2\n2050 82 3\n2090 73 4\n', encoding='ascii'
    )
    fresh = edi.ExperimentFactory.from_data_path(
        name='replacement', data_path=replacement, beam_mode=TOF, sample_form='powder', **KINDS
    )
    earlier.data = fresh.data
    assert (
        bank_names(project.experiments['det'].datasets[0].banks),
        float(earlier.data.intensity_meas[0]),
    ) == ([A, B], 77), (
        'Replacing the measured array retains its bank position and publishes the new data'
    )
    # This high-angle addition must leave the existing group first.
    project.experiments.add_from_edi_path(
        write_single(
            tmp_path / 'new_bank.edi', block('new_bank', 168, 8000, data=inline(MEASURED))
        )
    )
    assert list(project.experiments.names) == ['det', 'new_bank'], (
        'A higher-angle addition leaves the existing experiment first'
    )
    project.save_as(tmp_path / 'again')
    reopened = edi.Project.load(tmp_path / 'again')
    assert bank_names(reopened.experiments['det'].datasets[0].banks) == [A, B], (
        'Save and reopen retain the existing order after edits, added data and replacement'
    )


def write_single(path, text):
    path.write_text(text.replace('_edi.dataset_id pulse\n', ''), encoding='ascii')
    return path
