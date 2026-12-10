"""Actual-page execution/escape helper, shared by the system gates and manual runner.

Run with edi's Python from its repository root. The actual page and its actual
agreement function execute twice. A disabled kernel must reach that agreement
function and fail there; an import, selector, or unrelated exception is not proof.
"""

import runpy
import sys
import time
from pathlib import Path
from unittest.mock import patch

import edi
import numpy as np
from edi import verification

ROOT = Path(__file__).resolve().parents[3]
PAGES = {
    'fcj': 'pd-neut-cwl_LaB6_fcj-asymmetry',
    'beba': 'pd-neut-cwl_PbSO4_beba-asymmetry',
    'tof': 'pd-neut-tof_Fe_pseudo-voigt',
}


def disabled_profile(kind, text):
    lines = text.splitlines()
    if kind == 'tof':
        before = '_peak_profile.function tof_pseudo_voigt'
        replacement = [
            '_peak_profile.function tof_jorgensen',
            '_instrument_profile.rise_alpha_0 0.1',
            '_instrument_profile.rise_alpha_1 0.0',
            '_instrument_profile.decay_beta_0 0.1',
            '_instrument_profile.decay_beta_1 0.0',
        ]
        removed = ('_instrument_profile.broad_lorentz_',)
        expected_removed = 3
    elif kind == 'beba':
        limit = '_instrument_profile.asym_bb_limit '
        matches = [line for line in lines if line.startswith(limit)]
        assert len(matches) == 1, 'The BB escape reaches the original cutoff cell'
        before = matches[0]
        replacement = [limit + '0.0']
        removed = ()
        expected_removed = 0
    else:
        before = '_peak_profile.function cwl_tch_pseudo_voigt_fcj'
        replacement = ['_peak_profile.function cwl_tch_pseudo_voigt']
        removed = ('_instrument_profile.asym_fcj_',)
        expected_removed = 2
    assert lines.count(before) == 1 and before not in replacement, (
        'Each escape changes exactly one original function or cutoff declaration'
    )
    index = lines.index(before)
    lines[index : index + 1] = replacement
    kept = [line for line in lines if not line.startswith(removed)]
    assert len(lines) - len(kept) == expected_removed, (
        'The escape removes exactly the coefficients owned by the disabled profile'
    )
    return '\n'.join(kept) + '\n'


def exercise(kind):
    page = ROOT / 'docs/dev/verification' / f'{PAGES[kind]}.py'
    assert page.is_file(), f' missing capability: executable page {PAGES[kind]}'
    original_factory = edi.ExperimentFactory.from_cif_str
    original_agreement = verification.assert_patterns_agree
    for disabled in (False, True):
        state = {'comparisons': 0, 'rejected': False, 'changed': False}

        def factory(text, *, disabled=disabled, state=state):
            if disabled:
                text = disabled_profile(kind, text)
                state['changed'] = True
            return original_factory(text)

        def agreement(*args, disabled=disabled, state=state, **kwargs):
            for _label, expected, actual in args[0]:
                assert np.isfinite(expected).all() and np.isfinite(actual).all(), (
                    ' selector escape must produce finite profiles before agreement'
                )
            state['comparisons'] += 1
            try:
                return original_agreement(*args, **kwargs)
            except AssertionError:
                state['rejected'] = True
                if not disabled:
                    raise
                raise

        started = time.perf_counter()
        with (
            patch.object(edi.ExperimentFactory, 'from_cif_str', side_effect=factory),
            patch.object(verification, 'assert_patterns_agree', side_effect=agreement),
        ):
            try:
                runpy.run_path(str(page), run_name='__main__')
            except AssertionError:
                if not (disabled and state['rejected']):
                    raise
        print(f' {kind} disabled={disabled} page_seconds={time.perf_counter() - started:.6f}')
        assert state['comparisons'], ' page must reach its real agreement assertion'
        if disabled:
            assert state['changed'] and state['rejected'], (
                ' disabling the kernel must fail the actual page agreement assertion'
            )
    print(f' {kind}: original page green; disabled kernel rejected by page agreement')


if __name__ == '__main__':
    for name in sys.argv[1:] or PAGES:
        exercise(name)
