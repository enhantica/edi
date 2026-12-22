# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence never ends worse than one fit of everything it set out to fit."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[3]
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


def test_the_final_fit_keeps_one_displacement_for_a_shared_site(tmp_path):
    # La and Ba share a site. Without the example's own relation, each fit must tie them.
    case = 'pd-neut-cwl_lbco-hrpt'
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    project = edi.Project.load(str(target))
    project.analysis.constraints.remove('biso_Ba')
    for parameter in project.free_parameters:
        parameter.free = False
    sites = {site.id: site for site in project.structures['lbco'].atom_sites}
    sites['La'].adp_iso.free = True
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    assert len(report['relations_added']) == 1
    values = {site.id: site.adp_iso.value for site in project.structures['lbco'].atom_sites}
    assert values['La'] != 0.5
    assert values['Ba'] == values['La']
    # The following peer is not a direction of its own: no Tried list names it, while every
    # Accepted and every retry's removed direction is one the stage tried (ADR-0124).
    rows = [stage for stage in report['stages'] if stage['status'] != 'skipped']
    rows.append(report['one_fit'])
    for row in rows:
        assert 'structure.atom_sites[Ba].adp_iso' not in row['tried'], row['name']
        assert set(row['accepted']) <= set(row['tried']), row['name']
        assert set(row.get('retry_removed') or []) <= set(row['tried']), row['name']
    adp = next(stage for stage in report['stages'] if stage['name'] == 'adp')
    assert 'structure.atom_sites[La].adp_iso' in adp['tried']
    assert 'structure.atom_sites[La].adp_iso' in report['one_fit']['tried']
