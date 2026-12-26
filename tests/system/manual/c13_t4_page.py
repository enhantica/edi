""": execute the real page with independent operands and a kernel escape."""

import hashlib
import json
import runpy
import sys
from pathlib import Path
from unittest.mock import patch

import edi
import numpy as np
from edi import verification as verify

from tests.fixtures.public_verification import assert_calculation_grid

ROOT = Path(__file__).resolve().parents[3]
PAGE = ROOT / 'docs/dev/verification/pd-neut-cwl_LBCO_preferred-orientation.py'
MANIFEST = json.loads((ROOT / 'tests/fixtures/c13_t4_march/fullprof.json').read_text())


def _oracle():
    # The local project adds the instrument suffix; MANIFEST keeps upstream's identity.
    folder = ROOT / 'knowledge/verification/fullprof/pd-neut-cwl_lbco-hrpt_preferred-orientation'
    for name, digest in MANIFEST['files'].items():
        path = folder / name
        assert path.is_file(), ' missing capability: vendored independent FullProf project'
        assert hashlib.sha256(path.read_bytes()).hexdigest() == digest, (
            ' FullProf reference must remain byte-identical to diffraction-lib'
        )
    assert (folder / 'PROVENANCE.md').is_file(), ' independent assets need named provenance'
    # Independent parser for the pinned IGOR reference; no production oracle call.
    body = (folder / 'lbco.prf').read_text().split('BEGIN', 1)[1].split('END', 1)[0]
    rows = np.asarray([
        [float(v) for v in line.split()] for line in body.splitlines() if line.strip()
    ])
    background = np.loadtxt(folder / 'lbco.bac', comments='!')
    x = rows[:, 0]
    return x, rows[:, 2] - np.interp(x, background[:, 0] + 0.62040, background[:, 1])


def _setup_name(experiment):
    return 'March-corrected' if list(experiment.preferred_orientation) else 'random-powder'


def _grid_observer(reference, observed):
    use_grid = verify.use_reference_grid

    def observe_grid(experiment, grid):
        name = _setup_name(experiment)
        assert name not in observed, f'The {name} grid observer must run once before calculation'
        np.testing.assert_allclose(
            grid,
            reference,
            rtol=0,
            atol=1e-9,
            err_msg=f'The {name} FullProf grid must match the independent reference',
        )
        use_grid(experiment, grid)
        observed[name] = experiment

    return observe_grid


def _disable_march(analysis):
    changed = False
    for experiment in analysis._project.experiments:
        assert hasattr(experiment, 'preferred_orientation'), 'The page must expose the March model'
        for row in experiment.preferred_orientation:
            row.march_r.value = 1.0
            row.march_r.free = False
            changed = True
    return changed


def _execute(disabled, page=PAGE, *, initial=None):
    assert page.is_file(), ' missing capability: executable LBCO preferred-orientation page'
    x, oracle = _oracle()
    state = {'compared': False, 'disabled': False}
    grids = {}
    calculated = set()
    observe_grid = _grid_observer(x, grids)
    agreement = verify.assert_patterns_agree
    calculate = edi.Analysis.calculate
    fit = edi.Analysis.fit

    def disable(analysis):
        if disabled and _disable_march(analysis):
            state['disabled'] = True

    def calc(analysis, *args, **kwargs):
        names = []
        for experiment in analysis._project.experiments:
            name = _setup_name(experiment)
            assert grids.get(name) is experiment, (
                f'The {name} grid observer must run once before calculation'
            )
            assert_calculation_grid(experiment, x)
            if name == 'March-corrected':
                state['experiment'] = experiment
            names.append(name)
        disable(analysis)
        result = calculate(analysis, *args, **kwargs)
        calculated.update(names)
        return result

    def fitting(analysis, *args, **kwargs):
        disable(analysis)
        return fit(analysis, *args, **kwargs)

    def compare(triples, **kwargs):
        assert 'experiment' in state and triples, (
            ' page must compare an actual experiment against FullProf'
        )
        experiment = state['experiment']
        expected = verify.restrict_to_included(experiment, oracle)
        actual = verify.restrict_to_included(experiment, experiment.data.intensity_calc)
        for _label, reference, candidate in triples:
            np.testing.assert_allclose(
                reference,
                expected,
                rtol=0,
                atol=1e-9,
                err_msg=' self-oracle escape: comparison operand must be FullProf',
            )
            np.testing.assert_array_equal(
                candidate,
                actual,
                err_msg=' fabricated-candidate escape: compare the calculated experiment',
            )
        state['compared'] = True
        try:
            result = agreement(triples, **kwargs)
            # New per-page pins may tighten the inherited reference bounds, never weaken them.
            agreement(triples)
        except AssertionError:
            state['agreement_red'] = True
            raise
        else:
            return result

    with (
        patch.object(verify, 'use_reference_grid', side_effect=observe_grid),
        patch.object(verify, 'assert_patterns_agree', side_effect=compare),
        patch.object(verify, 'show_pattern_comparison') as display,
        patch.object(edi.Analysis, 'calculate', calc),
        patch.object(edi.Analysis, 'fit', fitting),
    ):
        try:
            runpy.run_path(str(page), init_globals=initial, run_name='__main__')
        except AssertionError:
            if not (disabled and state.get('agreement_red')):
                raise
    assert calculated == set(grids) == {'March-corrected', 'random-powder'}, (
        'Both independent grid observers must reach their actual calculations'
    )
    assert state['compared'] and display.call_count == 2, (
        'The page must reach numerical agreement and the display observer for both patterns'
    )
    if disabled:
        assert state['disabled'] and state.get('agreement_red'), (
            ' escape: setting the March factor to identity must make real page agreement RED'
        )


if __name__ == '__main__':
    _execute(sys.argv[1] == 'disabled')
    print(' actual page agreement and escape checked')
