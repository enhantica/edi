"""Rank diagnostics in the fitted Python result and published CIF."""

import math
import re

import edi
import gemmi
import pytest

from tests.fixtures.rank_deficiency.project import materialize
from tests.integration.py.test_dictionary_cif_contract import save_cif

COEFFICIENT_PATHS = {'experiment.background[1].coef', 'experiment.background[2].coef'}


def test_published_cif_keeps_values_without_finite_errors_for_dropped_columns(tmp_path):
    loaded = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    loaded.analysis.fit()
    written = save_cif(loaded, tmp_path / 'report.cif')
    document = gemmi.cif.read_file(str(written))
    tokens = [
        token for block in document for token in block.find_values('_pd_background.Chebyshev_coef')
    ]
    assert len(tokens) == 2, 'The published CIF contains both fitted polynomial coefficients'
    assert all(math.isfinite(gemmi.cif.as_number(token)) for token in tokens), (
        'An undetermined uncertainty does not discard the fitted coefficient value'
    )
    assert all(re.search(r'\([0-9]', token) is None for token in tokens), (
        'The published CIF must not attach a finite parenthesized error to a dropped column'
    )


@pytest.fixture(scope='module')
def degenerate_fits(tmp_path_factory):
    workspace = tmp_path_factory.mktemp('degenerate-fits')
    results = {}
    for case in ('exact', 'near'):
        loaded = edi.Project.load(materialize(workspace / case, case))
        results[case] = loaded.analysis.fit()
    return results


@pytest.mark.parametrize('case', ['exact', 'near'])
def test_degenerate_fit_exposes_undetermined_uncertainties(degenerate_fits, case):
    result = degenerate_fits[case]
    assert set(result.uncertainty) == COEFFICIENT_PATHS, (
        'The linear witness names both declared coefficient slots'
    )
    assert all(math.isnan(value) for value in result.uncertainty.values()), (
        'The consumer preserves undetermined uncertainty for both degenerate coefficients'
    )


@pytest.mark.parametrize('case', ['exact', 'near'])
def test_python_consumer_preserves_named_rank_diagnostics(degenerate_fits, case):
    result = degenerate_fits[case]
    assert getattr(result, '_rank_deficiency', None) == 1, (
        'The consumer preserves the one analytically dropped direction'
    )
    assert set(getattr(result, '_undetermined_columns', [])) == COEFFICIENT_PATHS, (
        'The consumer names both declared coefficients participating in the dropped direction'
    )
