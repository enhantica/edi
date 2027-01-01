# SPDX-License-Identifier: BSD-3-Clause
"""Validate the added full-fit references before checking retained catalogue entries."""

import json
import re
from decimal import Decimal
from functools import cache
from pathlib import Path, PurePosixPath

from tests.fixtures.metadata_transition import (
    example_constraints,
    fixed_copy_pins,
    linked_crysta_pins,
)
from tests.fixtures.metadata_transition.model_limit_pins import before_linked_cli_retake
from tests.fixtures.path_keys import repository_key

ROOT = Path(__file__).resolve().parents[3]
FULLPROF = ROOT / 'knowledge/fitting/fullprof'

# The entry, archive file, freed direction number, and FullProf symbol for each case.
ARCHIVED_DIRECTIONS = {
    'pd-neut-cwl_yalo3-al2o3-spodi': (
        'param.Al2O3.Al1.adp_iso.value',
        'fit.out',
        '28',
        'Biso_Al1_ph1',
    ),
    'pd-neut-cwl_yap-spodi_3k': (
        'param.Al2O3.Al1.adp_iso.value',
        'full-fit.out',
        '45',
        'Biso_Al1_ph2',
    ),
    'pd-neut-tof_cecoal-polaris': (
        'param.Al3.occupancy.value',
        'reference.json',
        '25',
        'Occ_Al3_ph1',
    ),
    'pd-neut-tof_cecoal-polaris_chebyshev': (
        'param.Al3.occupancy.value',
        'full-fit.out',
        '9',
        'Occ_Al3_ph1',
    ),
}


@cache
def archive_reference(case):
    key, filename, number, symbol = ARCHIVED_DIRECTIONS[case]
    archive = (FULLPROF / case / filename).read_text(encoding='utf-8')
    if filename.endswith('.json'):
        row = json.loads(archive, parse_float=Decimal)['fullprof_parameters'][number]
        assert row['symbol'] == symbol, 'The archived direction number must identify the Al3 site'
        value, sigma = row['value'], row['uncertainty']
    else:
        matches = re.findall(
            rf'Parameter number\s+{number}\s*:\s+{symbol}\s+([-+\d.Ee]+)'
            r'\s*\(\s*\+/-\s*([-+\d.Ee]+)',
            archive,
        )
        assert len(matches) == 1, 'The archive must identify the fitted direction exactly once'
        value, sigma = map(Decimal, matches[0])

    if key.endswith('.occupancy.value'):
        # Both Polaris archives use m/M = 4/8 for Al3, as documented in the
        # Chebyshev provenance. Restore both the site occupancy and its s.u.
        value *= 2
        sigma *= 2
        assert value > 1, 'The archived Al3 reference must exceed full site occupancy'
    else:
        assert value < 0, 'The archived Al1 Biso reference must lie below zero'
    assert sigma.is_finite() and sigma > 0, (
        'The freed archival direction must carry a positive s.u.'
    )
    return key, {
        'value': float(value),
        'kind': 'reference',
        'tol_abs': float(2 * sigma),
        'tol_rel': None,
    }


def retained_quantities(case, quantities):
    """Check the single added reference and return the quantities the old pins cover."""
    if case not in ARCHIVED_DIRECTIONS:
        return quantities
    key, expected = archive_reference(case)
    assert quantities.get(key) == expected, (
        f'{case} must retain the archived {key} value at twice its standard uncertainty'
    )
    return {name: amount for name, amount in quantities.items() if name != key}


def retained_expected_bytes(relative, data):
    """Reverse only the exact reference insertion, preserving all other bytes for hashing."""
    data = fixed_copy_pins.previous_bytes(relative, data)
    data = linked_crysta_pins.previous_bytes(relative, data)
    data = before_linked_cli_retake(repository_key(relative), data)
    data = example_constraints.previous_content(data)
    path = PurePosixPath(repository_key(relative))
    case = path.parent.name
    if path.parts != ('docs', 'user', 'cli', case, 'expected.json') or (
        case not in ARCHIVED_DIRECTIONS
    ):
        return data

    document = json.loads(data)
    original = retained_quantities(case, document['quantities'])
    key, entry = archive_reference(case)
    lines = json.dumps({key: entry}, indent=2).splitlines()[1:-1]
    member = '\n'.join('  ' + line for line in lines).encode()
    insertion = member + b',\n' if key.endswith('.occupancy.value') else b',\n' + member
    assert data.count(insertion) == 1, 'The exact archived reference insertion must occur once'
    previous = data.replace(insertion, b'', 1)
    assert json.loads(previous) == {**document, 'quantities': original}, (
        'Reversing the addition must preserve every other catalogue entry'
    )
    return previous
