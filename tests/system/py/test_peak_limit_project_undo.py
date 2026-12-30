# SPDX-License-Identifier: BSD-3-Clause
"""Holding a fitted peak at its limit is part of the Auto fit history entry."""

import json
import shutil

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    frozen_actor_probe,
    main_actor,
    native_result,
    qml,
    tool_call,
)

WIDTHS = ('broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w')
BEFORE = [[0.0, True, 0.017], [0.0, True, 0.029], [0.1, True, 0.031]]


def width_project(folder):
    folder.mkdir()
    (folder / 'structures').mkdir()
    (folder / 'experiments').mkdir()
    (folder / 'analysis').mkdir()
    (folder / 'project.edi').write_text('_edi.schema_version 3\n_metadata.name peak-limits\n')
    (folder / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n'
    )
    shutil.copyfile(
        ROOT / 'docs/user/cli/pd-neut-cwl_lab6-echidna_fcj-asymmetry/project/structures/lab6.edi',
        folder / 'structures/lab6.edi',
    )
    text = (ROOT / 'tests/fixtures/peak_limit_records/edge.edi').read_text()
    for field, before, after in zip(
        WIDTHS, ('0()', '0()', '0.1()'), ('0.000(17)', '0.000(29)', '0.100(31)'), strict=True
    ):
        tag = f'_instrument_profile.{field}'
        text = text.replace(f'{tag} {before}', f'{tag} {after}')
    (folder / 'experiments/edge.edi').write_text(text)
    return folder


def width_state(actor, paths):
    return qml(
        actor,
        '(function() {'
        'const table = Session.project.parameters;'
        'return ' + json.dumps(paths) + '.map(path => {'
        'for (let i = 0; i < table.count; ++i) {'
        'if (table.text(i, "path") !== path) continue;'
        'const p = table.item(i, "parameter");'
        'return [p.value, p.free, p.hasUncertainty ? p.uncertainty : null];'
        '}'
        'return null;'
        '});'
        '})()',
    )


def test_gaussian_limit_is_part_of_one_project_undo(main_actor, tmp_path):  # noqa: F811 - pytest fixture
    actor = main_actor([[]])
    project = width_project(tmp_path / 'peak-limits')
    assert actor.command('open', path=str(project))['reply']['opened'], (
        'Open the measured width fixture'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    parameters = actor.last['ui']['project']['parameters']
    widths = [
        next(row for row in parameters if row['path'].endswith('.' + field)) for field in WIDTHS
    ]
    paths = [row['path'] for row in widths]
    assert width_state(actor, paths) == BEFORE, (
        'The fixture loads three free terms with known uncertainties'
    )
    assert not actor.last['ui']['project']['can_undo'], (
        'The opened project has no older history entry'
    )

    auto = tool_call('run_fit_sequence', 'keep-gaussian-limit', givens={'subset': paths})
    actor.configure_turns([[auto]])
    actor.connect()
    actor.request('Auto fit these Gaussian parameters.')
    actor.until(lambda row: len(actor.responses()) == 1 and row['ui']['state'] == 'idle')
    report = native_result(actor.responses()[0])['report']
    assert report['status'] == 'completed', (
        f'Auto fit keeps and publishes the measured end: {report}'
    )
    after = width_state(actor, paths)
    assert [state[1:] for state in after] == [[False, None]] * 3, (
        'Publication holds the three Gaussian terms without uncertainties'
    )
    assert [state[0] for state in after] != [state[0] for state in BEFORE], (
        'The measured fit changed the widths before they were held'
    )
    assert actor.last['ui']['project']['can_undo'], 'Auto fit and the hold create a history entry'
    actor.command('undo')
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert width_state(actor, paths) == BEFORE, (
        'One ordinary project Undo restores the original values, Free flags and uncertainties'
    )
    assert not actor.last['ui']['project']['can_undo'], 'The fit and the hold are one history step'
