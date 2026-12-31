"""Keep exact current CLI pins separately attributed to their unchanged historical witnesses."""

import copy
import hashlib
import json
from pathlib import Path

HERE = Path(__file__).parent


def current_quantities(selected, historical, expected_bytes):
    receipt = json.loads((HERE / 'selector-current.json').read_text())
    assert hashlib.sha256(expected_bytes).hexdigest() == receipt['corpus_expected_sha256'], (
        'Current selector pins must first authenticate the unchanged complete engine corpus '
        'witness'
    )
    result = copy.deepcopy(historical)
    for name, pair in receipt['records'][selected]['quantity_changes'].items():
        assert (
            name in result
            and result[name]['kind'] == 'regression-pin'
            and result[name]['value'] == pair[0]
        ), 'A selector projection may replace only its exactly named historical regression value'
        bound = max(result[name]['tol_abs'] or 0, (result[name]['tol_rel'] or 0) * abs(pair[0]))
        assert abs(pair[1] - pair[0]) <= bound, (
            'A current exact regression pin must stay inside every unchanged historical corpus '
            'bound'
        )
        result[name]['value'] = pair[1]
    return result


def ladder_record():
    """The machine record of the ladder, without its time, as the engine program gives it too."""
    return json.loads((HERE / 'selector-current.json').read_text())['records']['ladder']['record']
