# SPDX-License-Identifier: BSD-3-Clause
"""A powder CIF is read by the names of its columns, and weights give 1/sqrt(weight) (ADR-0141).

cif_pow.dic on _pd_proc.ls_weight: "Weight applied to each profile point", 1/u^2 for an s.u. u, and
"A weight value of zero is used to indicate a data point not used for refinement". The weights are
chosen so that each uncertainty is worked out by hand.
"""

from __future__ import annotations

import csv
import shutil
import warnings
from pathlib import Path

import edi
import pytest

STRUCTURE = Path(__file__).parent / 'fixtures/scan_template/project/structures/cosio.edi'
HEAD = '#\ndata_sample\n_pd_block_id one\nloop_\n _first\n _second\n 1 2\n'
NAMES = ('_pd_proc_2theta_corrected', '_pd_proc_intensity_total', '_pd_proc_ls_weight')
# x, intensity, weight, uncertainty
ROWS = [
    ('20.300', '19.00', '0.25', 2.0),
    ('20.310', '10.50', '0.0625', 4.0),
    ('20.320', '12.00', '1.0e-02', 10.0),
    ('20.330', '18.50', '4', 0.5),
]


def _cif(rows: list[tuple[str, ...]], names: tuple[str, ...] = NAMES) -> str:
    return (
        'loop_\n' + ''.join(f'  {n}\n' for n in names) + ''.join('  '.join(r) + '\n' for r in rows)
    )


def _load(path: Path, beam_mode: str = 'constant wavelength') -> tuple[edi.BraggPdExperiment, str]:
    with warnings.catch_warnings(record=True) as said:
        warnings.simplefilter('always')
        experiment = edi.ExperimentFactory.from_data_path(
            name='lab', data_path=path, beam_mode=beam_mode, radiation_probe='neutron'
        )
    return experiment, ' '.join(str(w.message) for w in said)


def _read(path: Path, way: str) -> list[tuple[float, float, float]]:
    """The points of a CIF by one of the ways into a project: x, intensity, uncertainty."""
    if way == 'scan':
        folder = path.parent / 'copy'
        folder.mkdir()
        path = folder / edi._edi._copy_scan_file(str(path), str(folder))
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        data = (
            edi.ExperimentFactory.from_cif_path(path) if way == 'import' else _load(path)[0]
        ).data
    return list(zip(data.two_theta, data.intensity_meas, data.intensity_meas_su, strict=True))


def _file(tmp_path: Path, text: str, name: str = 'sample.cif') -> Path:
    path = tmp_path / name
    path.write_text(text)
    return path


@pytest.mark.parametrize('tag', ['_pd_proc_ls_weight', '_pd_proc.ls_weight', '_PD_proc_LS_weight'])
def test_each_uncertainty_is_one_over_the_root_of_its_weight(tmp_path: Path, tag: str) -> None:
    text = HEAD + _cif([r[:3] for r in ROWS], (*NAMES[:2], tag)) + 'data_next\n_pd_block_id two\n'
    experiment, said = _load(_file(tmp_path, text))
    data = experiment.data
    assert list(data.two_theta) == [float(r[0]) for r in ROWS]
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)
    assert tag in said
    assert 'weights' in said


def test_the_weight_is_found_by_its_name_and_not_its_place(tmp_path: Path) -> None:
    text = HEAD + _cif([(r[0], r[2], r[1]) for r in ROWS], (NAMES[0], NAMES[2], NAMES[1]))
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)


def test_a_weight_of_zero_leaves_its_point_out(tmp_path: Path) -> None:
    rows = [r[:3] for r in ROWS]
    rows[2] = (*rows[2][:2], '0.0')
    experiment, said = _load(_file(tmp_path, HEAD + _cif(rows)))
    assert list(experiment.data.intensity_meas_su) == [2.0, 4.0, 0.0, 0.5]
    assert experiment.unmeasured_points == 1
    assert '1 of 4 points' in said


@pytest.mark.parametrize('weight', ['-0.5', 'nan', 'inf', 'none'])
def test_a_weight_that_is_none_is_refused_with_its_line_and_column(
    tmp_path: Path, weight: str
) -> None:
    rows = [r[:3] for r in ROWS]
    rows[1] = (*rows[1][:2], weight)
    line = (HEAD + _cif(rows)).splitlines().index('  '.join(rows[1])) + 1
    with pytest.raises(Exception, match=f'line {line}.*_pd_proc_ls_weight'):
        _load(_file(tmp_path, HEAD + _cif(rows)))


def test_only_the_first_of_two_lists_is_read_and_said(tmp_path: Path) -> None:
    calculated = [(r[0], '11.0', '0.1') for r in ROWS] + [('99.0', '11.0', '0.1')]
    text = HEAD + _cif([r[:3] for r in ROWS]) + 'data_calculated\n' + _cif(calculated)
    experiment, said = _load(_file(tmp_path, text))
    assert list(experiment.data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert "first of the file's 2 lists of a measured pattern" in said


def test_a_time_of_flight_pattern_is_read_too(tmp_path: Path) -> None:
    names = ('_pd_meas_time_of_flight', *NAMES[1:])
    data = _load(_file(tmp_path, HEAD + _cif([r[:3] for r in ROWS], names)), 'time-of-flight')[
        0
    ].data
    assert list(data.time_of_flight) == [float(r[0]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)


def test_a_third_column_of_uncertainties_stays_one(tmp_path: Path) -> None:
    names = (*NAMES[:2], '_pd_proc_intensity_total_su')
    text = 'data_sample\n' + _cif([r[:3] for r in ROWS], names)
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.intensity_meas_su) == [float(r[2]) for r in ROWS]


POINTS = 12
VARIED = [str(100 + 37 * i) for i in range(POINTS)]


def _weighted(weights: list[str]) -> str:
    rows = [(f'{20 + i}.5', y, w) for i, (y, w) in enumerate(zip(VARIED, weights, strict=True))]
    return 'data_a\n' + _cif(rows)


def test_equal_weights_are_kept(tmp_path: Path) -> None:
    experiment, said = _load(_file(tmp_path, _weighted(['0.25'] * POINTS)))
    assert list(experiment.data.intensity_meas_su) == [2.0] * POINTS
    assert 'square root' not in said


def test_a_very_large_weight_is_left_out_at_the_load_as_on_reopening(tmp_path: Path) -> None:
    # An uncertainty of 1e-8 among tens: a saved project takes it for not measured.
    weights = ['0.01'] * (POINTS - 1) + ['1e16']
    experiment, said = _load(_file(tmp_path, _weighted(weights)))
    kept = [10.0] * (POINTS - 1) + [0.0]
    assert list(experiment.data.intensity_meas_su) == kept
    assert experiment.unmeasured_points == 1
    assert 'left out' in said or 'not measured' in said
    experiment.instrument.setup_wavelength = 1.5
    project = edi.Project(name='p')
    project.structures.add_from_edi_path(STRUCTURE)
    link = edi.LinkedStructure()
    link.structure_id = 'cosio'
    experiment.linked_structures.add(link)
    project.experiments.add(experiment)
    project.save_as(str(tmp_path / 'saved'))
    again = edi.Project.load(str(tmp_path / 'saved')).experiments['lab']
    assert list(again.data.intensity_meas_su) == kept


def test_only_weights_of_zero_are_refused(tmp_path: Path) -> None:
    with pytest.raises(Exception, match='every weight in the column _pd_proc_ls_weight is 0'):
        _load(_file(tmp_path, _weighted(['0'] * POINTS)))


def test_uncertainties_win_over_weights(tmp_path: Path) -> None:
    names = (*NAMES, '_pd_proc_intensity_total_su')
    rows = [(*r[:3], str(5 + i)) for i, r in enumerate(ROWS)]
    experiment, said = _load(_file(tmp_path, 'data_a\n' + _cif(rows, names)))
    assert list(experiment.data.intensity_meas_su) == [5.0, 6.0, 7.0, 8.0]
    assert 'the weights in _pd_proc_ls_weight only leave points out' in said


IMPORTED = (
    'data_lab\n_pd_block_id one\n_diffrn_radiation_probe neutron\n'
    '_diffrn_radiation_wavelength 1.54\n'
)


@pytest.mark.parametrize('way', ['import', 'load'])
@pytest.mark.parametrize('width', [3, 4], ids=['weights', 'both'])
def test_an_import_and_a_load_take_the_weights_alike(tmp_path: Path, way: str, width: int) -> None:
    # 1/sqrt(0.103) = 3.1158848; the third point has a weight of 0.
    names = ('_pd_meas_2theta_scan', *NAMES[1:], '_pd_proc_intensity_total_su')
    rows = [
        ('20.0', '19', '0.103', '3.0'),
        ('20.1', '26', '0.04', '6.0'),
        ('20.2', '31', '0', '7.0'),
        ('20.3', '18', '0.25', '2.5'),
    ]
    path = _file(tmp_path, IMPORTED + _cif([r[:width] for r in rows], names[:width]))
    if way == 'load':
        experiment, said = _load(path)
    else:
        with warnings.catch_warnings(record=True) as notes:
            warnings.simplefilter('always')
            experiment = edi.ExperimentFactory.from_cif_path(path)
        said = ' '.join(str(note.message) for note in notes)
    su = [3.0, 6.0, 0.0, 2.5] if width == 4 else [3.1158848, 5.0, 0.0, 2.0]
    assert list(experiment.data.intensity_meas_su) == pytest.approx(su, rel=1e-7)
    assert 'weight of 0' in said
    assert '_pd_proc_ls_weight not read' not in said


SU = '_pd_proc_intensity_total_su'
WEIGHT = '_pd_proc_ls_weight'
CHOICES = {
    # names after x and y; each point's bracket and cells; its s.u. by hand, None where not read
    'su, else weight': (
        (SU, WEIGHT),
        [('', '3', '1'), ('', '?', '0.25'), ('', '5', '?')],
        [3.0, 2.0, 5.0],
    ),
    'neither': ((SU, WEIGHT), [('', '3', '1'), ('', '?', '?'), ('', '5', '1')], [3.0, None, 5.0]),
    'su missing': ((SU,), [('', '3'), ('', '?'), ('', '5')], [3.0, None, 5.0]),
    'bracket, else weight': (
        (WEIGHT,),
        [('(4)', '1'), ('', '0.25'), ('(7)', '1')],
        [4.0, 2.0, 7.0],
    ),
    'su, else bracket': ((SU,), [('', '3'), ('(6)', '?'), ('', '5')], [3.0, 6.0, 5.0]),
    'some brackets': ((), [('(4)',), ('',), ('(7)',)], [4.0, None, 7.0]),
    # Uncertainties of zero count as missing, so the square roots of 400 and 900 stand for them.
    'left out beside no usable su': (
        (SU, WEIGHT),
        [('', '0', '1'), ('', '0', '0'), ('', '0', '1')],
        [20.0, 0.0, 30.0],
    ),
}


@pytest.mark.parametrize('way', ['import', 'load'])
@pytest.mark.parametrize('case', CHOICES)
def test_an_import_and_a_load_choose_the_same_for_each_point(
    tmp_path: Path, way: str, case: str
) -> None:
    names, cells, want = CHOICES[case]
    counts = ('400', '625', '900')
    rows = [
        (f'2{i}.0', y + mark, *rest)
        for i, (y, (mark, *rest)) in enumerate(zip(counts, cells, strict=True))
    ]
    path = _file(tmp_path, IMPORTED + _cif(rows, ('_pd_meas_2theta_scan', NAMES[1], *names)))
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        data = (
            edi.ExperimentFactory.from_cif_path(path) if way == 'import' else _load(path)[0]
        ).data
    assert list(data.two_theta) == [20.0 + i for i, su in enumerate(want) if su is not None]
    assert list(data.intensity_meas_su) == [su for su in want if su is not None]


MEAS = ('_pd_meas_2theta_scan', '_pd_proc_intensity_total')
TWELVE = [(f'{20 + i}.0', str(16 + 7 * i)) for i in range(12)]


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
def test_equal_weights_stay_exact_beside_a_column_that_gives_nothing(
    tmp_path: Path, way: str
) -> None:
    rows = [(*row, '?', '0.25') for row in TWELVE]
    path = _file(tmp_path, IMPORTED + _cif(rows, (*MEAS, SU, WEIGHT)))
    assert _read(path, way) == [(float(x), float(y), 2.0) for x, y in TWELVE]


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
def test_each_point_keeps_the_rule_of_the_column_that_gave_its_uncertainty(
    tmp_path: Path, way: str
) -> None:
    # Ten equal values of the column were not measured; the weights beside them stay.
    rows = [(*row, *(('3', '?') if i < 10 else ('?', '0.25'))) for i, row in enumerate(TWELVE)]
    path = _file(tmp_path, IMPORTED + _cif(rows, (*MEAS, SU, WEIGHT)))
    want = [(float(x), float(y), float(y) ** 0.5) for x, y in TWELVE[:10]]
    want += [(float(x), float(y), 2.0) for x, y in TWELVE[10:]]
    assert _read(path, way) == [pytest.approx(row, rel=1e-9) for row in want]


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
@pytest.mark.parametrize('names', [(), (SU,), (WEIGHT,)], ids=['two columns', 'su', 'weight'])
def test_a_negative_point_without_any_uncertainty_is_left_out(
    tmp_path: Path, way: str, names: tuple[str, ...]
) -> None:
    counts = ('16', '25', '36', '-3')
    rows = [(f'{10 + i}.0', y, *('?' for _ in names)) for i, y in enumerate(counts)]
    path = _file(tmp_path, IMPORTED + _cif(rows, (*MEAS, *names)))
    assert _read(path, way) == [(10.0, 16.0, 4.0), (11.0, 25.0, 5.0), (12.0, 36.0, 6.0)]


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
def test_a_measured_point_below_zero_is_judged_on_the_whole_pattern(
    tmp_path: Path, way: str
) -> None:
    # Only the two points below zero were measured; the second's uncertainty is zero in effect.
    rows = [(*row, '?', '0.25') for row in TWELVE]
    rows += [('40.0', '-3', '2', '?'), ('41.0', '-3', '1e-9', '?')]
    path = _file(tmp_path, IMPORTED + _cif(rows, (*MEAS, SU, WEIGHT)))
    want = [(float(x), float(y), 2.0) for x, y in TWELVE]
    assert _read(path, way)[:13] == [*want, (40.0, -3.0, 2.0)]


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
@pytest.mark.parametrize(
    ('intensity', 'su'), [('1.90E4(3)', '315'), ('19.0(12)', '1.25'), ('19.0(12)', '1.15')]
)
def test_a_bracket_that_is_the_column_rounded_agrees_with_it(
    tmp_path: Path, way: str, intensity: str, su: str
) -> None:
    rows = [('20.0', intensity, su), ('21.0', '25', '5')]
    path = _file(tmp_path, IMPORTED + _cif(rows, (*MEAS, SU)))
    assert [s for _, _, s in _read(path, way)] == [float(su), 5.0]


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
def test_a_bracket_that_contradicts_the_column_is_refused_with_its_row(
    tmp_path: Path, way: str
) -> None:
    names = (*MEAS, SU)
    # 16(4) and 4.1 agree in the digits given; 25(5) and 7 do not.
    good = [('20.0', '16(4)', '4.1'), ('21.0', '25', '5')]
    folder = tmp_path / 'good'
    folder.mkdir()
    assert [s for _, _, s in _read(_file(folder, IMPORTED + _cif(good, names)), way)] == [4.1, 5.0]
    path = _file(tmp_path, IMPORTED + _cif([good[0], ('21.0', '25(5)', '7')], names))
    line = path.read_text().splitlines().index('21.0  25(5)  7') + 1
    if way == 'import':
        # An import refuses the pattern, and keeps the rest of the experiment (crysta ADR-0106).
        with pytest.warns(
            match=r'point 2: _pd_proc_intensity_total gives the s\.u\. 5 in brackets'
        ):
            data = edi.ExperimentFactory.from_cif_path(path).data
        assert len(data.intensity_meas) == 0
        return
    with pytest.raises(edi.IoError, match=rf'line {line}: 25\(5\) gives another uncertainty'):
        _read(path, way)


@pytest.mark.parametrize('way', ['import', 'load', 'scan'])
@pytest.mark.parametrize(
    ('names', 'text'),
    [((), '10 100 11\n121 12 144\n'), ((SU,), '10 100\n10 11 121\n11 12 144\n12\n')],
    ids=['two columns', 'three columns'],
)
def test_a_row_that_goes_over_two_lines_stays_one_point(
    tmp_path: Path, way: str, names: tuple[str, ...], text: str
) -> None:
    path = _file(tmp_path, IMPORTED + _cif([], (*MEAS, *names)) + text)
    assert _read(path, way) == [(10.0, 100.0, 10.0), (11.0, 121.0, 11.0), (12.0, 144.0, 12.0)]


@pytest.mark.parametrize('weight', ['-1', 'none'])
def test_an_import_refuses_a_weight_that_is_none(tmp_path: Path, weight: str) -> None:
    names = ('_pd_meas_2theta_scan', '_pd_meas_intensity_total', NAMES[2])
    rows = [('20.0', '19', '0.1'), ('20.1', '26', weight)]
    with pytest.raises(Exception, match=r'point 2: the weight .* is negative or no number'):
        edi.ExperimentFactory.from_cif_path(_file(tmp_path, IMPORTED + _cif(rows, names)))


def test_uncertainties_in_brackets_win_over_weights(tmp_path: Path) -> None:
    rows = [(r[0], f'{r[1]}(31)', r[2]) for r in ROWS]
    data = _load(_file(tmp_path, 'data_a\n' + _cif(rows)))[0].data
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == [0.31] * 4


@pytest.mark.parametrize(
    ('written', 'value', 'su'),
    [
        ('1.90E2(3)', 190.0, 3.0),
        ('19.00e+1(31)', 190.0, 3.1),
        ('1900e-1(20)', 190.0, 2.0),
        ('190(4)', 190.0, 4.0),
        ('1.9E2(3.5)', 190.0, 350.0),
    ],
)
def test_brackets_count_in_the_last_digit_and_the_exponent(
    tmp_path: Path, written: str, value: float, su: float
) -> None:
    text = 'data_a\n' + _cif([(r[0], written) for r in ROWS], NAMES[:2])
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.intensity_meas) == pytest.approx([value] * 4)
    assert list(data.intensity_meas_su) == pytest.approx([su] * 4)


@pytest.mark.parametrize('suffix', ['_su', '_esd', '_sigma'])
def test_every_name_of_the_uncertainty_is_known(tmp_path: Path, suffix: str) -> None:
    names = (NAMES[0], NAMES[1] + suffix, NAMES[1])
    data = _load(_file(tmp_path, 'data_a\n' + _cif([(r[0], r[2], r[1]) for r in ROWS], names)))[0]
    assert list(data.data.intensity_meas_su) == [float(r[2]) for r in ROWS]


def test_two_spellings_of_the_weight_are_refused_by_name(tmp_path: Path) -> None:
    text = 'data_a\n' + _cif([(*r[:3], '7') for r in ROWS], (*NAMES, '_pd_proc.ls_weight'))
    with pytest.raises(Exception, match=r'_pd_proc_ls_weight and _pd_proc\.ls_weight'):
        _load(_file(tmp_path, text))


@pytest.mark.parametrize('beam_mode', ['constant wavelength', 'time-of-flight'])
def test_the_other_axis_is_refused_with_both_words(tmp_path: Path, beam_mode: str) -> None:
    tof = beam_mode == 'constant wavelength'
    names = ('_pd_meas_time_of_flight' if tof else NAMES[0], *NAMES[1:])
    path = _file(tmp_path, 'data_a\n' + _cif([r[:3] for r in ROWS], names))
    with pytest.raises(Exception, match=f'{names[0]} is .*, and the experiment takes ') as refusal:
        _load(path, beam_mode)
    assert '2θ' in str(refusal.value)
    assert 'time of flight' in str(refusal.value)


def test_a_project_whose_linked_cif_has_the_other_axis_opens_without_it(
    tmp_path: Path, capfd
) -> None:
    su = '_pd_proc_intensity_total_su'
    experiment = _load(
        _file(tmp_path, 'data_a\n' + _cif([r[:3] for r in ROWS], (*NAMES[:2], su)))
    )[0]
    experiment.instrument.setup_wavelength = 1.5
    project = edi.Project(name='p')
    project.structures.add_from_edi_path(STRUCTURE)
    link = edi.LinkedStructure()
    link.structure_id = 'cosio'
    experiment.linked_structures.add(link)
    project.experiments.add(experiment)
    project.save_as(str(tmp_path / 'saved'))
    saved = tmp_path / 'saved/experiments/lab.edi'
    text = saved.read_text()
    assert text.rindex('loop_') < text.index('_data.')  # the measured points end the file
    saved.write_text(text[: text.rindex('loop_')] + '_data_source.path lab.cif\n')
    names = ('_pd_meas_time_of_flight', NAMES[1], su)
    for linked, points in ((names, 0), ((NAMES[0], *names[1:]), len(ROWS))):
        (tmp_path / 'saved/lab.cif').write_text('data_a\n' + _cif([r[:3] for r in ROWS], linked))
        capfd.readouterr()
        again = edi.Project.load(str(tmp_path / 'saved')).experiments['lab']
        said = capfd.readouterr().err
        refused = 'lab.cif: its position _pd_meas_time_of_flight is time of flight, ' in said
        assert refused == (points == 0), said
        assert (len(again.data.two_theta) if again.data else 0) == points


def test_rows_of_two_lines_are_read_as_the_list_says(tmp_path: Path) -> None:
    # The last points stand on one line: a reader of lines would drop them.
    names = (*NAMES[:2], '_pd_proc_intensity_total_su')
    plain = [r[:3] for r in ROWS]
    packed = _cif(plain[:2], names) + '  '.join(v for r in plain[2:] for v in r) + '\n'
    data = _load(_file(tmp_path, 'data_a\n' + packed))[0].data
    assert list(data.two_theta) == [float(r[0]) for r in ROWS]


def test_numbers_in_a_text_are_no_points(tmp_path: Path) -> None:
    names = (*NAMES[:2], '_pd_proc_intensity_total_su')
    text = 'data_a\n_note\n;\n90 1 1\n;\n' + _cif([r[:3] for r in ROWS], names)
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.two_theta) == [float(r[0]) for r in ROWS]


CALCULATED = ('_pd_proc_2theta_corrected', '_pd_calc_intensity_total', '_pd_proc_ls_weight')


@pytest.mark.parametrize('place', ['before', 'after'])
def test_a_calculated_list_is_never_the_measurement(tmp_path: Path, place: str) -> None:
    measured = _cif([r[:3] for r in ROWS], (*NAMES[:2], '_pd_proc_intensity_total_su'))
    calculated = _cif([(r[0], '11.0', '0.1') for r in ROWS], CALCULATED)
    text = 'data_a\n' + (calculated + measured if place == 'before' else measured + calculated)
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == [float(r[2]) for r in ROWS]


def test_a_file_with_only_a_calculated_list_is_refused(tmp_path: Path) -> None:
    text = 'data_a\n' + _cif([r[:3] for r in ROWS], CALCULATED)
    with pytest.raises(Exception, match='no list of a measured pattern'):
        _load(_file(tmp_path, text))


def test_a_wider_list_is_read_by_its_names(tmp_path: Path) -> None:
    names = ('_pd_data_point_id', '_pd_calc_intensity_total', NAMES[2], NAMES[1], NAMES[0])
    rows = [(str(i), '7.0', r[2], r[1], r[0]) for i, r in enumerate(ROWS)]
    data = _load(_file(tmp_path, 'data_a\n' + _cif(rows, names)))[0].data
    assert list(data.two_theta) == [float(r[0]) for r in ROWS]
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)


@pytest.mark.parametrize('name', ['_pd_calc_intensity_total', '_pd_proc_intensity_bkg_calc'])
def test_a_third_column_of_something_else_is_refused_by_name(tmp_path: Path, name: str) -> None:
    text = 'data_a\n' + _cif([r[:3] for r in ROWS], (*NAMES[:2], name))
    with pytest.raises(Exception, match=f'{name} is neither the uncertainty nor the weight'):
        _load(_file(tmp_path, text))


@pytest.mark.parametrize(
    'text',
    [
        '\ufeffdata_a\n' + _cif([r[:3] for r in ROWS]),
        'data_a\nloop_ # weights\n'
        + '\n'.join(NAMES)
        + ' # names\n'
        + '\n'.join(' '.join(r[:3]) + ' # row' for r in ROWS),
        'data_a\n' + _cif([tuple(f"'{v}'" for v in r[:3]) for r in ROWS]),
        'data_a\n' + _cif([('\n'.join(v for r in ROWS for v in r[:3]),)]),
        'data_a\nloop_ ' + ' '.join(NAMES) + ' ' + ' '.join(v for r in ROWS for v in r[:3]) + '\n',
        'data_a\n_note\n;\n' + _cif([('1', '2', '3')]) + ';\n' + _cif([r[:3] for r in ROWS]),
    ],
    ids=['byte-order mark', 'comments', 'quoted', 'one value a line', 'one line', 'text field'],
)
def test_every_way_cif_writes_a_list_is_read(tmp_path: Path, text: str) -> None:
    path = tmp_path / 'sample.cif'
    path.write_text(text, encoding='utf-8')
    data = _load(path)[0].data
    assert list(data.two_theta) == [float(r[0]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)


def test_rows_with_an_unknown_value_are_skipped_and_said(tmp_path: Path) -> None:
    rows = [r[:3] for r in ROWS]
    rows[1] = (*rows[1][:2], '?')
    experiment, said = _load(_file(tmp_path, 'data_a\n' + _cif(rows)))
    assert list(experiment.data.two_theta) == [20.3, 20.32, 20.33]
    assert '1 row with an unknown value' in said


def test_reflections_beside_a_weighted_pattern_stay_reflections(tmp_path: Path) -> None:
    names = tuple('_refln_' + n for n in ('index_h', 'index_k', 'index_l'))
    names += ('_refln_F_squared_meas', '_refln_F_squared_sigma')
    rows = [('1', '0', '0', '12.0', '3.0'), ('1', '1', '0', '30.0', '5.0')]
    text = 'data_a\n' + _cif(rows, names) + _cif([r[:3] for r in ROWS])
    experiment = edi.ExperimentFactory.from_data_path(
        name='x',
        data_path=_file(tmp_path, text),
        sample_form='single crystal',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
    )
    assert list(experiment.refln.intensity_meas) == [12.0, 30.0]


SCAN = Path(__file__).resolve().parent / 'fixtures/scan_template/project'
EXACT = '# uncertainties: exact'


def _scan_chi_square(folder: Path, uncertainty: str, heading: list[str]) -> float:
    """Of the first file, fitted with one uncertainty in every row."""
    shutil.copytree(SCAN, folder)
    data = folder / 'experiments/d20_scan'
    first, *others = sorted(data.iterdir())
    for path in others:
        path.unlink()
    lines = first.read_text(encoding='utf-8').splitlines()
    rows = [line.split() for line in lines if len(line.split()) == 3 and line.strip()[0].isdigit()]
    kept = [line for line in lines if line.startswith('TEMP')]
    points = [f'{x} {y} {uncertainty}' for x, y, _ in rows]
    first.write_text('\n'.join(kept + heading + points) + '\n', encoding='utf-8')
    project = edi.Project.load(folder)
    project.analysis.fit()
    with (folder / 'analysis/results.csv').open(encoding='utf-8') as table:
        return float(next(csv.DictReader(table))['fit_result.reduced_chi_square'])


def test_a_scan_keeps_the_uncertainties_that_its_copy_calls_exact(tmp_path: Path) -> None:
    # Twice the uncertainty is a quarter of chi-square (written to two digits), unless the counts
    # replace both.
    once = _scan_chi_square(tmp_path / 'a', '5', [EXACT])
    twice = _scan_chi_square(tmp_path / 'b', '10', [EXACT])
    assert once / twice == pytest.approx(4, rel=0.03)
    judged = _scan_chi_square(tmp_path / 'c', '10', [])
    assert abs(judged / twice - 1) > 0.1
