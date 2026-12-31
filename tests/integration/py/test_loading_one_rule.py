# SPDX-License-Identifier: BSD-3-Clause
"""Hand-authored powder inputs with independent point and uncertainty oracles."""

import re
import warnings
from math import sqrt

import edi
import pytest


def load(path):
    return edi.ExperimentFactory.from_data_path(
        name='authored',
        data_path=path,
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        scattering_type='bragg',
    ).data


def write(path, text):
    path.write_text(text, encoding='ascii')
    return path


def points(data):
    return list(zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True))


def assert_points(data, expected, message):
    actual = points(data)
    assert len(actual) == len(expected), f'{message}. The admitted bin count is exact.'
    for row, wanted in zip(actual, expected, strict=True):
        assert row == pytest.approx(wanted, abs=1e-12), (
            f'{message}. Each bin has its own coordinate, count and uncertainty.'
        )
        if wanted[2] == 0:
            assert row[2] == 0, 'An unmeasured bin has exactly zero weight'


# ADR-0126's 27.1 positive-only cases: an explicit s.u.; missing and negative s.u.
# use sqrt(counts); zero or practically zero among measured errors is unmeasured.
POSITIVE_TEXT = '20 100 2\n21 144\n22 81 -3\n23 64 0\n24 49 1e-14\n25 36 4\n'
POSITIVE_POINTS = [(20, 100, 2), (21, 144, 12), (22, 81, 9), (23, 64, 0), (24, 49, 0), (25, 36, 4)]
SIGNED_TEXT = '26 0 2\n27 -6 3\n28 0\n29 -5 -1\n30 0 0\n31 -4 1e-14\n'
SIGNED_POINTS = [(26, 0, 2), (27, -6, 3), (30, 0, 0), (31, -4, 0)]


@pytest.mark.parametrize(
    'signed', [False, True], ids=('positive-only', 'same-positives-with-signed')
)
def test_plain_data_preserves_positive_admission_and_weights(tmp_path, signed):
    source = write(tmp_path / 'counts.xye', POSITIVE_TEXT + (SIGNED_TEXT if signed else ''))
    actual = [row for row in points(load(source)) if row[1] > 0]
    assert actual == POSITIVE_POINTS, (
        'The same positive observations retain their 27.1 uncertainties'
    )


def test_plain_data_distinguishes_measured_empty_and_missing_signed_rows(tmp_path):
    source = write(tmp_path / 'signed.xye', POSITIVE_TEXT + SIGNED_TEXT)
    assert_points(
        load(source),
        POSITIVE_POINTS + SIGNED_POINTS,
        'Measured signed bins are weighted, unmeasured bins weigh zero, missing bins are out',
    )


def test_negative_outlier_cannot_validate_a_positive_placeholder_column(tmp_path):
    positive = [(20 + i, (10 + i) ** 2, 1) for i in range(10)]
    body = ''.join(f'{x} {y} {su}\n' for x, y, su in positive)
    reference = [(x, y, sqrt(y)) for x, y, _ in positive]
    assert_points(
        load(write(tmp_path / 'positive.xye', body)), reference, 'Unit errors are placeholders'
    )
    signed = load(write(tmp_path / 'signed.xye', body + '30 -7 2\n'))
    assert [row for row in points(signed) if row[1] > 0] == reference, (
        'A differing negative-bin s.u. cannot turn positive placeholders into measured errors'
    )


MEASURED = 'data_pattern\nloop_\n_pd_meas_2theta_scan\n_pd_meas_intensity_total\n'
WEIGHT = '_pd_proc_ls_weight\n'


def test_cif_equal_weights_are_literal(tmp_path):
    # pdCIF ls_weight: w = 1/u². Twelve identical weights of 4 imply u = 0.5,
    # even with widely differing counts and a column long enough to look like placeholders.
    expected = [(20 + i, (10 + i) ** 2, 0.5) for i in range(12)]
    body = ''.join(f'{x} {y} 4\n' for x, y, _ in expected)
    source = write(tmp_path / 'equal.cif', MEASURED + WEIGHT + body)
    assert_points(load(source), expected, 'Equal named least-squares weights are exact')


def test_cif_all_zero_weights_explains_why_refinement_has_no_points(tmp_path):
    body = ''.join(f'{20 + i} {100 + i} 0\n' for i in range(12))
    source = write(tmp_path / 'zero.cif', MEASURED + WEIGHT + body)
    with pytest.raises((ValueError, RuntimeError)) as caught:
        load(source)
    message = str(caught.value).replace(source.name, '')
    assert re.search(r'\b_pd_proc_ls_weight\b', message, re.IGNORECASE), (
        'The refusal names the least-squares weight column'
    )
    zero = r'(?:\bzero\b|(?<![\w.])0(?:\.0+)?(?!\w|\.\d))'
    assert re.search(
        rf'\b(?:weights?|_pd_proc_ls_weight)\b[^;\n]*?{zero}|{zero}\s+weights?\b',
        message,
        re.IGNORECASE,
    ), 'The refusal identifies the zero weights as the problem'
    assert re.search(
        r'\b(?:no (?:points|observations)(?: (?:remain|left))? (?:for|to)|'
        r'(?:all|every) (?:points?|observations?)(?: (?:is|are))? (?:out of|excluded from))'
        r'(?: (?:a|the))? (?:fit|fitting|refine|refinement)\b',
        message,
        re.IGNORECASE,
    ), 'The refusal explains that every point is excluded from fitting'


def test_cif_wrapped_measured_loop_uses_su_and_zero_weight_excludes_a_point(tmp_path):
    # Distinct coordinates and values in each loop make taking or mixing one conspicuous.
    source = write(
        tmp_path / 'mixed.cif',
        MEASURED
        + '_pd_meas_intensity_total_su\n'
        + WEIGHT
        + "'20.5' '80' # the next two tokens complete this row\n"
        '2 16\n'
        '21.5 121 3 25 # 1/sqrt(25) must give way to the measured 3\n'
        '22.5 160\n4 36\n'
        '23.5 169 4.5 0\n'
        'loop_\n_pd_proc_2theta_corrected\n_pd_calc_intensity_total\n_pd_proc_ls_weight\n'
        '50 900 100\n51 901 144\n'
        'loop_\n_refln_index_h\n_refln_index_k\n_refln_index_l\n_refln_intensity_meas\n'
        '1 0 0 333\n2 0 0 444\n',
    )
    with warnings.catch_warnings(record=True) as seen:
        warnings.simplefilter('always')
        data = load(source)
    assert_points(
        data,
        [(20.5, 80, 2), (21.5, 121, 3), (22.5, 160, 4), (23.5, 169, 0)],
        'Only the measured loop supplies x and y, and the zero-weight bin stays out of the fit',
    )
    messages = '\n'.join(str(item.message) for item in seen)
    assert re.search(
        r'uncertainties[^\n]*_pd_meas_intensity_total_su[^\n]*'
        r'weights[^\n]*_pd_proc_ls_weight[^\n]*leave points out',
        messages,
        re.IGNORECASE,
    ), 'The import names which column gives uncertainties and which excludes points'
    assert re.search(
        r'\b1 point\b[^\n]*\bweight of 0\b[^\n]*left out of the fit', messages, re.IGNORECASE
    ), 'The import counts the point excluded by zero weight'


def test_cif_unknown_third_column_is_named_in_refusal(tmp_path):
    tag = '_lab_not_an_uncertainty'
    source = write(tmp_path / 'detectors.cif', MEASURED + tag + '\n20 100 5\n21 121 6\n')
    with pytest.raises((ValueError, RuntimeError), match=re.escape(tag)):
        load(source)


@pytest.mark.parametrize('count', [18, 19], ids=['19-lines-use-columns', '20-lines-use-grid'])
def test_fullprof_grid_requires_twenty_lines_and_includes_both_endpoints(tmp_path, count):
    # FullProf Ins=0: N = (end - start)/step + 1 and x_i = start + i*step.
    # ADR-0081 tries this format only from 20 physical lines, including the header.
    end = 20 + (count - 1) / 2
    source = write(
        tmp_path / 'grid.dat',
        f'20 0.5 {end}\n' + ''.join(f'{(10 + i) ** 2}\n' for i in range(count)),
    )
    if count == 18:
        assert_points(load(source), [(20, 0.5, end)], 'A short file keeps its one column point')
    else:
        with pytest.warns(UserWarning, match='read as start, step and end'):
            data = load(source)
        expected = [(20 + i / 2, (10 + i) ** 2, 10 + i) for i in range(count)]
        assert_points(data, expected, 'The inclusive FullProf axis has all nineteen intensities')


def test_fullprof_short_grid_keeps_the_column_point_and_names_both_counts(tmp_path):
    source = write(
        tmp_path / 'short.dat', '20 0.5 29.5\n' + ''.join(f'{(10 + i) ** 2}\n' for i in range(19))
    )
    with pytest.warns(UserWarning, match=r'\b20 lines, 1 point read\b'):
        data = load(source)
    assert_points(data, [(20, 0.5, 29.5)], 'Nineteen intensities cannot fill twenty grid points')


def test_first_point_that_looks_like_a_fullprof_header_remains_a_point(tmp_path):
    source = write(tmp_path / 'ordinary.dat', '0.5 0.01 0.9\n0.51 100 3\n0.52 121 4\n')
    assert_points(
        load(source),
        [(0.5, 0.01, 0.9), (0.51, 100, 3), (0.52, 121, 4)],
        'The first row of x/y/s.u. is a point',
    )


def test_three_number_title_does_not_change_five_column_reflections(tmp_path):
    source = write(
        tmp_path / 'reflections.hkl', '20 0.5 23\n1 1 0 41 2\n2 1 0 73 4\n3 2 0 290 9\n'
    )
    experiment = edi.ExperimentFactory.from_data_path(
        name='authored', data_path=source, sample_form='single crystal'
    )
    data = experiment.refln
    assert list(
        zip(
            data.index_h,
            data.index_k,
            data.index_l,
            data.intensity_meas,
            data.intensity_meas_su,
            strict=True,
        )
    ) == [
        (1, 1, 0, 41, 2),
        (2, 1, 0, 73, 4),
        (3, 2, 0, 290, 9),
    ], 'The reflection reader takes h/k/l, intensity and s.u. independently of the title'


def test_two_points_below_a_long_comment_header_are_counted(tmp_path, capfd):
    header = ''.join(f'# Instrument note {i}\n' for i in range(24))
    source = write(tmp_path / 'small.xye', header + '20 100 3\n21 121 4\n')
    with warnings.catch_warnings(record=True) as seen:
        warnings.simplefilter('always')
        data = load(source)
    assert_points(
        data, [(20, 100, 3), (21, 121, 4)], 'Both measured points survive the long comment header'
    )
    out, err = capfd.readouterr()
    messages = '\n'.join([*(str(item.message) for item in seen), out, err])
    assert re.search(r'\b26\s+lines,?\s+2\s+points\s+read\b', messages, re.IGNORECASE), (
        'The load reports the authored total of 26 lines and two points'
    )
