# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence never ends worse than one fit of everything it set out to fit."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / 'docs/user/cli'
CASE = 'pd-neut-tof_ncaf-wish'


def _load(tmp_path: Path, name: str) -> edi.Project:
    target = tmp_path / name
    shutil.copytree(EXAMPLES / CASE / 'project', target)
    return edi.Project.load(str(target))


def test_auto_fit_ends_no_worse_than_one_fit_of_its_parameters(tmp_path):
    # The app's Auto fit runs on a project with nothing selected.
    auto = _load(tmp_path, 'auto')
    for parameter in auto.free_parameters:
        parameter.free = False
    report = auto.fit_sequence()

    one_fit = report['one_fit']
    assert one_fit is not None and one_fit['tried']
    if one_fit['status'] == 'accepted':
        assert report['reason'] == 'one_fit_lower'
        assert report['weighted_sum_of_squares'] == one_fit['weighted_sum_of_squares']
    elif one_fit['weighted_sum_of_squares'] is not None:
        assert report['weighted_sum_of_squares'] <= one_fit['weighted_sum_of_squares']


def test_a_stage_whose_refit_fails_is_undone_and_the_sequence_goes_on(tmp_path):
    # With nothing selected, the first WISH bank's widths run to NaN on the held-width refit.
    auto = _load(tmp_path, 'auto')
    for parameter in auto.free_parameters:
        parameter.free = False
    report = auto.fit_sequence()

    assert report['status'] == 'completed'
    undone = [stage for stage in report['stages'] if stage['status'] == 'undone']
    assert undone and all(stage['accepted'] == [] for stage in undone)
    assert all(
        'reduced_set_failed:' in stage['reason'] or stage['reason'].startswith('engine_refusal')
        for stage in undone
    )
    later = {stage['name']: stage['status'] for stage in report['stages']}
    assert later['adp'] in {'accepted', 'reduced'}
    assert later['coordinates'] in {'accepted', 'reduced'}
