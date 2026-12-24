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
    r'fix it|fix one|constrain it',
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
        legend = ' '.join(
            line.strip() for line in text.splitlines() if 'undetermined' in line.casefold()
        )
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
            if 'undetermined' in row.get_text(' ', strip=True).casefold()
        )
    assert RANK_ADVICE.search(legend) is None, (
        f'The exact-fit uncertainty legend never attributes zero variance to rank loss: {legend}'
    )
