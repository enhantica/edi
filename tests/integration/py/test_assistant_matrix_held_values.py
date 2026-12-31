"""Compare held values with the independent FullProf catalogue."""

import pytest

from tools import assistant_matrix as matrix


@pytest.fixture(autouse=True)
def fixed_examples(monkeypatch):
    monkeypatch.setattr(matrix, 'CASES', matrix.ROOT / 'tests/fixtures/projects')


@pytest.mark.parametrize(
    ('rule', 'path', 'label', 'held'),
    [
        (
            'calibration:no_anchor',
            'experiment.instrument.calib_d_to_tof_offset',
            'calib_d_to_tof_offset',
            0.0,
        ),
        ('physical_check:occupancy', 'structure.atom_sites[Al3].occupancy', 'Al3.occupancy', 1.0),
    ],
    ids=['fixed-value', 'physical-check'],
)
def test_a_catalogue_hold_does_not_hide_the_reported_value_or_count(rule, path, label, held):
    case = 'pd-neut-tof_cecoal-polaris_chebyshev'
    quantities = matrix.load(matrix.CASES / case / 'expected.json', {})['quantities']
    key = f'param.{label}.value'
    reference = quantities[key]
    count = quantities['n_free']['value']
    assert abs(held - reference['value']) > reference['tol_abs'], (
        'The reported hold must be outside the independent FullProf tolerance'
    )
    report = {
        'n_free': count,
        'parameters': [
            {'name': name[6:-6], 'label': name[6:-6], 'value': spec['value']}
            for name, spec in quantities.items()
            if name.startswith('param.') and name.endswith('.value')
        ],
        'held': [],
        'rwp': quantities['rwp']['value'],
        'reduced_chi_square': quantities['reduced_chi_square']['value'],
    }
    assert not matrix.compare(case, report)['failed'], (
        'The control report must agree with the independent catalogue before adding the hold'
    )
    report['n_free'] = count - 1
    report['parameters'] = [row for row in report['parameters'] if row['label'] != label]
    report['held'] = [{'path': path, 'rule': rule, 'value': held}]
    failed = matrix.compare(case, report)['failed']
    assert [row for row in failed if row.startswith('n_free')] == [
        f'n_free {count - 1} vs {count}'
    ], 'The comparison must use the reported count without crediting the held direction'
    assert len(failed) == 2 and any(
        (key in row or path in row) and str(held) in row for row in failed
    ), 'The only other difference must describe the actual out-of-tolerance held value'
