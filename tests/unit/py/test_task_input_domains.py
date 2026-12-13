"""Current catalogue custody accepts only the two independently archived states."""

from pathlib import Path

import pytest

from tests.fixtures.e04_t11_wasm import written
from tests.fixtures.metadata_transition import (
    descent_sources,
    microstructure_inputs,
    schema_six_inputs,
    task_inputs,
)
from tests.fixtures.stop_defaults import example_inputs

ROOT = Path(__file__).resolve().parents[3]


@pytest.fixture(scope='module')
def authenticated_inputs():
    return {case: written.inputs(ROOT, case) for case in ('lbco', 'ncaf')}


def _archived_default(name, data):
    before_descent = descent_sources.previous_bytes(name, data)
    return example_inputs.previous_bytes(
        name, schema_six_inputs.previous_profile_bytes(name, before_descent)
    )


@pytest.mark.parametrize('case', ['lbco', 'ncaf'])
def test_each_catalogue_source_pair_is_exact_and_idempotent(case):
    if case == 'lbco':
        for source_name, entry in example_inputs.rows().items():
            current = (ROOT / source_name).read_bytes()
            before = entry['before_text'].encode()

            assert _archived_default(source_name, current) == before, (
                'Each changed example retains its exact former input before the default transition'
            )
            before_descent = descent_sources.previous_bytes(source_name, current)
            staged = microstructure_inputs.previous_content(
                schema_six_inputs.previous_content(before_descent)
            )
            assert example_inputs.previous_content(staged) == before, (
                'A staged copy retains the same complete source identity as its named example'
            )
            for changed in (
                current + b'\n# unarchived byte\n',
                current + b'\n_minimizer.max_iterations 999\n',
                current.replace(b'data_', b'data_changed_', 1),
            ):
                if changed == current:
                    continue
                with pytest.raises(AssertionError):
                    _archived_default(source_name, changed)
    name = 'docs/user/cli/' + written.CASES[case] + '/project/analysis/analysis.edi'
    row = task_inputs.rows()[name]
    original = task_inputs.archived(row['before_sha256'])
    for state in ('before_sha256', 'after_sha256'):
        data = task_inputs.archived(row[state])
        recovered = task_inputs.previous_bytes(name, data)
        assert recovered == original, (
            'Each authenticated endpoint projects to the exact independently archived before bytes'
        )
        assert task_inputs.previous_bytes(name, recovered) == original, (
            'Applying the exact source projection twice preserves its authenticated byte identity'
        )


@pytest.mark.parametrize('case', ['lbco', 'ncaf'])
@pytest.mark.parametrize(
    'change',
    [
        b'\n_peak_profile.cutoff_widths 1.25\n',
        b'\n_minimizer.descent fast_descent\n',
        b'\n_metadata.description "unrecorded input"\n',
    ],
    ids=lambda value: (
        value
        .decode()
        .replace('_peak_profile.cutoff_widths', '_peak.cutoff_fwhm')
        .replace('\n', r'\n')
    ),
)
def test_source_pair_refuses_unarchived_science_condition_or_metadata(case, change):
    name = 'docs/user/cli/' + written.CASES[case] + '/project/analysis/analysis.edi'
    row = task_inputs.rows()[name]
    for state in ('before_sha256', 'after_sha256'):
        with pytest.raises(AssertionError, match='entire independently archived source'):
            task_inputs.previous_bytes(name, task_inputs.archived(row[state]) + change)


@pytest.mark.parametrize('case', ['lbco', 'ncaf'])
def test_actual_current_catalogue_inputs_preserve_their_original_raw_custody(
    case, authenticated_inputs
):
    fixture, raw, source, _names, banks = authenticated_inputs[case]
    assert source == ROOT / fixture['project'] and banks, (
        'Current catalogue sources retain their original raw and conditioning capture'
    )
    assert raw['labels'] and raw['n_data'] > len(raw['labels']), (
        'No-solve custody retains complete independent raw parameter and point dimensions'
    )
