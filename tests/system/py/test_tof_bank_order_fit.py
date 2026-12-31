# SPDX-License-Identifier: BSD-3-Clause
"""A bank permutation preserves a tied joint fit and leaves scan traversal alone."""

import math
import subprocess
import sys

import edi
import pytest

from tests.fixtures.bank_order.project import CHI_SQUARE_LIMIT, write_project


def fit_record(path, route):
    if route == 'library':
        project = edi.Project.load(path)
        result = project.analysis.fit()
        report = edi.machine_report(project, result, edi.VerbosityEnum.COMPACT)
    else:
        finished = subprocess.run(
            [
                sys.executable,
                '-m',
                'edi',
                'fit',
                str(path),
                '--report',
                'machine',
                '--verbosity',
                'compact',
            ],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        assert finished.returncode == 0, (
            f'The command-line joint fit finishes successfully: {finished.stderr}'
        )
        project = edi.Project.load(path)
        report = finished.stdout
    fields = dict(line.split('=', 1) for line in report.splitlines() if '=' in line)
    assert fields['converged'] == 'true', 'The joint fit converges before comparing results'
    values = {}
    for name in ('bank2', 'bank10'):
        bank = project.experiments[name]
        values[f'{name}.scale'] = bank.linked_structures[0].scale.value
        values[f'{name}.background'] = bank.background_terms[0].coef.value
    assert all(map(math.isfinite, values.values())), 'Both named banks have finite fitted values'
    assert values['bank2.scale'] > 0, 'The independently fitted scale is measurably positive'
    assert values['bank10.scale'] == pytest.approx(2 * values['bank2.scale'], rel=1e-6), (
        'The two-to-one scale relation still names bank10 as the dependent bank'
    )
    assert math.isfinite(float(fields['reduced_chi_square'])), 'The fitted statistic is finite'
    counts = int(fields['n_points_fitted']), int(fields['n_free'])
    assert counts == (30, 3), 'All 30 observations and exactly three independent variables fit'
    degrees_of_freedom = counts[0] - counts[1]
    values['total chi-square'] = float(fields['reduced_chi_square']) * degrees_of_freedom
    return project, values


@pytest.mark.parametrize('route', ['library', 'cli'])
def test_joint_fit_and_tied_bank_keep_their_identity_in_either_order(tmp_path, route):
    low = write_project(tmp_path, 'bank-low-first')
    high = write_project(tmp_path, 'bank-high-first')
    first, first_values = fit_record(low, route)
    second, second_values = fit_record(high, route)
    for project, order in ((first, ['bank2', 'bank10']), (second, ['bank10', 'bank2'])):
        banks = project.experiments['powder'].datasets[0].banks
        assert [bank.name for bank in banks] == order, (
            'The joint fit actually used the two different saved bank orders'
        )
    # The statistic uses the configured stopping limit; saved parameter text has finite precision.
    a = first_values.pop('total chi-square')
    b = second_values.pop('total chi-square')
    assert a == pytest.approx(b, rel=CHI_SQUARE_LIMIT, abs=1e-7), (
        'Permuting banks retains the total joint chi-square within the fit tolerance'
    )
    assert first_values == pytest.approx(second_values, rel=1e-6), (
        'Each bank keeps its own fitted scale and background after permutation'
    )


def test_bank_angle_order_does_not_change_scan_file_order(tmp_path):
    project = edi.Project.load(write_project(tmp_path, 'bank-order-scan'))
    rows = []
    project.analysis.fit(on_file_complete=rows.append)
    assert [row.file_name for row in rows] == ['pulse_2.xye', 'pulse_10.xye'], (
        'Scan files keep their numerical acquisition order regardless of their detector angles'
    )
