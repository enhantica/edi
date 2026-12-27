"""Fitted cell lengths and shape terms of shipped examples."""

from pathlib import Path

EXAMPLES = Path(__file__).parents[3] / 'docs/user/cli'
PROFILE = ('instrument_profile.', 'peak_profile.')
# A profile has no width or no pulse without these: zero is no value they could go to.
NEEDED = ('.broad_gauss_u', '.broad_gauss_v', '.broad_gauss_w', '.rise_alpha_1')


def cells_of(project, *, fitted=False):
    """Return selected cell lengths, requiring an uncertainty after fitting."""
    found = set()
    for structure in project.structures:
        length = {name: getattr(structure.cell, f'length_{name}') for name in 'abc'}
        for name, parameter in length.items():
            if parameter.free and (not fitted or parameter.uncertainty):
                found.add((structure.name, name))
    return found


def profile_terms(report):
    """Return each fitted shape term, in uncertainties."""
    return {
        row['path']: abs(row['value']) / row['su']
        for row in report['parameters']
        if row['su'] and row['path'].partition('.')[2].startswith(PROFILE)
    }


def named(report, path):
    """Return whether the report says something about this fitted term besides its value."""
    term = path.rpartition('.')[2]
    return path in report['undetermined'] or any(
        term in text for text in report.get('hints') or []
    )


def without_use(terms):
    """Return the terms below one uncertainty that could as well be zero."""
    return [path for path, sure in terms.items() if sure < 1 and not path.endswith(NEEDED)]
