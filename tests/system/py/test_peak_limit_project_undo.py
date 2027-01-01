# SPDX-License-Identifier: BSD-3-Clause
"""Holding a fitted peak at its limit is part of the Auto fit history entry."""

import json
import re
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    frozen_actor_probe,
    main_actor,
    native_result,
    qml,
    tool_call,
)

WIDTHS = ('broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w')
WIDTHS_BEFORE = [[0.0, True, 0.017], [0.0, True, 0.029], [0.1, True, 0.031]]
LAB_MIXING = ('peak_profile.mixing_eta_0', 'peak_profile.mixing_eta_1')
LAB_BEFORE = [[0.5, True, 0.013], [0.0, True, 0.0007]]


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
        ROOT
        / 'tests/fixtures/projects/pd-neut-cwl_lab6-echidna_fcj-asymmetry'
        / 'project/structures/lab6.edi',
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


def lead_sulfate_project(folder):
    source = ROOT / 'tests/fixtures/projects/pd-neut-xray-cwl_pbso4-d1a-lab/project'
    shutil.copytree(source, folder)
    for file in folder.rglob('*.edi'):
        text = re.sub(r'(?<=\d)\(\)(?=\s|$)', '', file.read_text())
        file.write_text(text.replace('_fitting_mode.type joint', '_fitting_mode.type single'))
    lab = folder / 'experiments/lab.edi'
    text = lab.read_text()
    for before, marked in (
        ('_peak_profile.mixing_eta_0 0.5', '_peak_profile.mixing_eta_0 0.500(13)'),
        ('_peak_profile.mixing_eta_1 0', '_peak_profile.mixing_eta_1 0.0000(7)'),
        ('_instrument_profile.broad_gauss_w 0.008', '_instrument_profile.broad_gauss_w 0.008()'),
        ('pbso4 0.001', 'pbso4 0.001()'),
    ):
        assert before + '\n' in text, f'The laboratory fixture has its published start: {before}'
        text = text.replace(before + '\n', marked + '\n', 1)
    lab.write_text(text)
    return folder


def parameter_state(actor, names):
    return qml(
        actor,
        json.dumps(names) + '.map(name => {'
        'const p = Session.project.parameterNamed(name);'
        'return p ? [p.value, p.free, p.hasUncertainty ? p.uncertainty : null] : null;'
        '})',
    )


def finish_auto_fit(actor, identity, subset, **arguments):
    auto = tool_call('run_fit_sequence', identity, givens={'subset': subset}, **arguments)
    actor.configure_turns([[auto]])
    actor.connect()
    actor.request('Auto fit these selected parameters.')
    actor.until(lambda row: len(actor.responses()) == 1 and row['ui']['state'] == 'idle')
    report = native_result(actor.responses()[0])['report']
    assert report['status'] == 'completed', (
        f'Auto fit keeps and publishes the measured end: {report}'
    )
    return report


def check_one_undo(actor, names, before):
    assert actor.last['ui']['project']['can_undo'], 'The fit and the hold create a history entry'
    actor.command('undo')
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert parameter_state(actor, names) == before, (
        'One ordinary project Undo restores the original values, Free flags and uncertainties'
    )
    assert not actor.last['ui']['project']['can_undo'], 'The fit and the hold are one history step'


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
    names = [f'edge.instrument_profile.{field}' for field in WIDTHS]
    assert parameter_state(actor, names) == WIDTHS_BEFORE, (
        'The fixture loads three free terms with known uncertainties'
    )
    assert not actor.last['ui']['project']['can_undo'], (
        'The opened project has no older history entry'
    )

    finish_auto_fit(actor, 'keep-gaussian-limit', paths)
    after = parameter_state(actor, names)
    assert [state[1:] for state in after] == [[False, None]] * 3, (
        'Publication holds the three Gaussian terms without uncertainties'
    )
    assert [state[0] for state in after] != [state[0] for state in WIDTHS_BEFORE], (
        'The measured fit changed the widths before they were held'
    )
    check_one_undo(actor, names, WIDTHS_BEFORE)


def test_pbso4_mixing_limit_is_part_of_one_project_undo(main_actor, tmp_path):  # noqa: F811
    actor = main_actor([[]])
    project = lead_sulfate_project(tmp_path / 'lead-sulfate')
    assert actor.command('open', path=str(project))['reply']['opened'], (
        'Open the measured two-bank PbSO4 witness'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    names = [f'lab.{field}' for field in LAB_MIXING]
    paths = [f'experiments[lab].{field}' for field in LAB_MIXING]
    before = parameter_state(actor, names)
    assert all(state is not None for state in before), (
        'Both laboratory mixing terms appear in the actual parameter table'
    )
    for state, authored in zip(before, LAB_BEFORE, strict=True):
        assert state[:2] == authored[:2] and state[2] == pytest.approx(
            authored[2], rel=0, abs=1e-15
        ), f'The laboratory bank loads the authored values, Free flags and uncertainties: {before}'
    assert not actor.last['ui']['project']['can_undo'], 'Opening the fixture leaves empty history'

    report = finish_auto_fit(
        actor,
        'keep-pbso4-mixing-limit',
        [
            *paths,
            'experiments[lab].instrument_profile.broad_gauss_w',
            'experiments[lab].linked_structures[pbso4].scale',
        ],
        scope={'experiments': ['lab']},
    )
    assert report['scope'] == ['lab'] and report['fitting_mode'] == 'single', (
        'The adopted Auto fit belongs to the lab bank of the two-bank project'
    )
    level, slope = parameter_state(actor, names)
    assert slope[0] > 0 and level[0] + 159.975 * slope[0] == pytest.approx(1.0, abs=1e-8), (
        'The nonconstant mixing reaches one at the last unexcluded laboratory observation'
    )
    assert [level[1:], slope[1:]] == [[False, None], [False, None]], (
        'The fitted slope and the tied constant are both fixed without uncertainties'
    )
    check_one_undo(actor, names, before)
