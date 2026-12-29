"""An exact full-rank fit has zero variance without a lost parameter direction."""

import math
import re

import edi
import pytest
from edi import __main__ as cli

from tests.fixtures.rank_deficiency.lifecycles import materialize
from tests.system.py.test_tutorial_display_tables import document

RANK_ADVICE = re.compile(
    r'cannot determine|do not determine|cannot separate|told apart|rank deficien|'
    r'fix it|fix one|constrain it|no data near',
    re.IGNORECASE,
)


@pytest.mark.parametrize('surface', ['cli', 'html'])
def test_exact_full_rank_fit_legend_does_not_claim_rank_loss(tmp_path, capsys, surface):
    source = materialize(tmp_path / 'perfect', 'perfect')
    if surface == 'cli':
        exit_code = cli.main(['fit', str(source), '--verbosity', 'full'])
        assert exit_code == 0, 'The actual command completes the authored exact fit'
        text = capsys.readouterr().out
        coefficient = next(
            line for line in text.splitlines() if 'experiment.background[1].coef' in line
        )
        assert 'undetermined' in coefficient.casefold(), (
            'The CLI keeps the prescribed uncertainty label for the exactly fitted coefficient'
        )
        legend = text_legend(text)
    else:
        project = edi.Project.load(source)
        fit = project.analysis.fit()
        assert fit._rank_deficiency == 0, 'A nonzero constant design column gives full rank'
        assert math.isnan(fit.uncertainty['experiment.background[1].coef']), (
            'Zero residual variance leaves the s.u. of the fitted constant undetermined'
        )
        project.report.html_offline = False
        report = document(project.display.fit.results())
        cells = [cell.get_text(' ', strip=True) for cell in report.select('td')]
        assert any('undetermined' in cell.casefold() for cell in cells), (
            'The HTML fit table labels the s.u. of the exactly fitted constant as undetermined'
        )
        legend = ' '.join(
            row.get_text(' ', strip=True)
            for row in report.select('li')
            if row.get_text(' ', strip=True).startswith('undetermined')
        )
    assert RANK_ADVICE.search(legend) is None, (
        f'The exact-fit uncertainty legend never attributes zero variance to rank loss: {legend}'
    )


def text_legend(text):
    lines = text.splitlines()
    starts = [index for index, line in enumerate(lines) if line.startswith('  - undetermined')]
    assert len(starts) == 1, 'The text table has one undetermined uncertainty legend'
    (start,) = starts
    legend = [lines[start].strip()]
    for line in lines[start + 1 :]:
        if not line.startswith('      '):
            break
        legend.append(line.strip())
    return ' '.join(legend)


def advice_of(surface, source, capsys, *, fit):
    """The legend's text on the undetermined parameters, and the parameters marked so above it."""
    if surface == 'cli':
        assert cli.main(['fit', str(source), '--verbosity', 'full']) == 0, (
            'The command completes the fit with undetermined directions'
        )
        text = capsys.readouterr().out
        lines = [line.strip() for line in text.splitlines()]
        marked = [
            re.search(r'\w+\]?\.background\[\w+\]\.coef', line)
            for line in lines
            if 'undetermined' in line and not line.startswith('- ')
        ]
        assert all(marked), 'Every parameter marked undetermined is given with its full path'
        names = [tuple(re.findall(r'\w+', name[0])[:3]) for name in marked]
        return text_legend(text), names
    project = edi.Project.load(source)
    if fit:
        result = project.analysis.fit()
        assert len(result._undetermined_columns) == 4 and result._rank_deficiency == 2, (
            'Each of the two banks leaves one direction of its two coefficients open'
        )
        project.save()
    project.report.html_offline = False
    page = document(project.display.fit.results())
    rows = [
        [cell.get_text(' ', strip=True) for cell in row.select('td')] for row in page.select('tr')
    ]
    names = [
        tuple(row[1:4])  # datablock, category, entry
        for row in rows
        if 'undetermined' in row
    ]
    return ' '.join(
        row.get_text(' ', strip=True)
        for row in page.select('li')
        if row.get_text(' ', strip=True).startswith('undetermined')
    ), names


@pytest.mark.parametrize('mode', ['joint', 'pooled'])
@pytest.mark.parametrize('surface', ['cli', 'html', 'reopened'])
def test_independent_groups_say_how_many_parameters_must_be_fixed(tmp_path, capsys, surface, mode):
    # Two banks with a pair of equal background columns each: two groups, one parameter to fix in
    # each. The project files keep the unknown uncertainties, not the count.
    source = materialize(tmp_path / mode, mode)
    legend, names = advice_of(surface, source, capsys, fit=True)
    count = '2'
    if surface == 'reopened':
        legend, names = advice_of(surface, source, capsys, fit=False)
        count = 'at least one'
    advice = f'. The data cannot separate them, so {count} of them must be fixed.'
    assert legend.endswith(advice), (
        f'The legend gives one count for all groups, or at least one without it: {legend}'
    )
    assert sorted(names) == [
        (dataset, 'background', term) for dataset in ('alpha', 'omega') for term in ('1', '2')
    ], f'The parameters the count is of are each marked once, with dataset and row: {names}'
    listed = legend.partition('rank shows it: ')[2].removesuffix(advice).split(', ')
    assert sorted(listed) == sorted(
        f'background term {term} ({dataset})' for dataset in ('alpha', 'omega') for term in (1, 2)
    ), f'The legend names each parameter once, with its row and dataset: {listed}'
    assert legend.count('must be fixed') == 1, 'The legend gives the advice once for all groups'
