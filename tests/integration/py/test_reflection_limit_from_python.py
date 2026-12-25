"""The reflection limit of a single-crystal fit, set from Python (ADR-0050).

One nickel atom at the origin gives every reflection the same F², so a fit of the scale alone has
the weighted mean of the reflections it used as its answer. That mean shows which ones they were.
"""

import re

import edi
import pytest

from tests.fixtures.fitting_correctness.equal_reflections import MEASURED, SOURCE, write


def weighted_mean(rows):
    weights = [1 / su**2 for _, su in rows]
    return sum(w * value for w, (value, _) in zip(weights, rows, strict=True)) / sum(weights)


@pytest.mark.parametrize(
    ('limit', 'used'),
    [(None, 4), (0, 3), (6.9, 3), (7, 2)],
    ids=['none', 'zero', 'below-7', 'exactly-7'],
)
def test_fit_uses_the_reflections_above_the_limit(tmp_path, limit, used):
    project = edi.Project.load(write(tmp_path))
    assert project.analysis.threshold_sigma is None, 'A file without a limit fits every reflection'
    project.analysis.threshold_sigma = limit
    assert project.analysis.threshold_sigma == limit, 'The limit reads back as it was set'
    project.experiment.linked_structures[0].scale.free = True

    result = project.analysis.fit()

    assert result.success, 'A fit of the scale alone converges'
    project.analysis.calculate()
    calculated = [row.intensity_calc for row in project.experiment.refln]
    assert calculated == pytest.approx([weighted_mean(MEASURED[:used])] * 4, rel=1e-6), (
        f'With the limit {limit} the fit uses {used} of the 4 reflections'
    )


def test_the_limit_is_saved_and_can_be_taken_away(tmp_path):
    project = edi.Project.load(SOURCE)
    project.analysis.threshold_sigma = 3.5
    project.save_as(tmp_path / 'limited')
    text = (tmp_path / 'limited/analysis/analysis.edi').read_text()
    assert re.search(r'^_refine_ls\.threshold_sigma\s+3\.5$', text, re.MULTILINE), (
        'The saved analysis states the limit'
    )
    opened = edi.Project.load(tmp_path / 'limited')
    assert opened.analysis.threshold_sigma == 3.5, 'The saved limit is there again when opened'
    opened.analysis.threshold_sigma = None
    opened.save_as(tmp_path / 'free')
    assert edi.Project.load(tmp_path / 'free').analysis.threshold_sigma is None, (
        'None takes the limit out of the project'
    )


@pytest.mark.parametrize('value', [-1, float('nan'), float('inf')])
def test_a_limit_that_is_no_multiple_is_refused(value):
    analysis = edi.Project.load(SOURCE).analysis
    analysis.threshold_sigma = 2
    with pytest.raises(ValueError, match=r'_refine_ls\.threshold_sigma'):
        analysis.threshold_sigma = value
    assert analysis.threshold_sigma == 2, 'A refused limit leaves the earlier one'
