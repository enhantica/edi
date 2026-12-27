"""What Auto fit of a shipped example says about its cell and the terms of its profile."""

from pathlib import Path

EXAMPLES = Path(__file__).parents[3] / 'docs/user/cli'
PROFILE = (
    'instrument_profile.',
    'peak_profile.',
    'instrument.calib_twotheta_offset',
    'instrument.calib_d_to_tof_offset',
)
# A profile has no width or no pulse without these: zero is no value they could go to.
NEEDED = ('.broad_gauss_u', '.broad_gauss_v', '.broad_gauss_w', '.rise_alpha_1')


def cells_of(project):
    """Return the uncertainty of each fitted cell length."""
    found = {}
    for structure in project.structures:
        length = {name: getattr(structure.cell, f'length_{name}') for name in 'abc'}
        for name, parameter in length.items():
            if parameter.free and parameter.uncertainty:
                found[structure.name, name] = parameter.uncertainty
    return found


def uncertain_cells(plain, auto):
    """Return the lengths over twice as uncertain in `auto`, with how many times."""
    both = plain.keys() & auto.keys()
    return {key: auto[key] / plain[key] for key in both if auto[key] > 2 * plain[key]}


def warned_lengths(report):
    """Return the cell lengths the report warns about."""
    return sorted(row['name'] for row in (report.get('blurred_cell') or {}).get('lengths', []))


def not_warned(report, uncertain):
    """Return those of the uncertain lengths that the report has no warning about."""
    warned = warned_lengths(report)
    return {
        (structure, axis): times
        for (structure, axis), times in uncertain.items()
        if f'{structure}.cell.length_{axis}' not in warned
    }


def profile_terms(report):
    """Return each fitted term of the profile or offset, in uncertainties."""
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
