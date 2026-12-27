"""Exercise large scan confirmation through six real desktop assistant runs.

Run with an already built assistant probe in the app environment:

    python -m pytest tests/fixtures/scan_app/check_assistant_pattern_confirmation.py

The full desktop replay is opt-in. It kept the 501 inputs and all six cases while
the per-PR runtime audit retained its existing limits.
"""

import os
import shutil

import pytest

from tests.fixtures.scan_app.harness import SMALL, copy_project, files
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies
from tests.system.py.test_e11_t5_dev_native_integration import qml, tool_call


def saved_scan(folder, mode, *, save_patterns, count):
    project = copy_project(SMALL, folder, mode=mode)
    analysis = project / 'analysis/analysis.edi'
    text = analysis.read_text()
    assert f'_fitting_mode.type {mode}\n' in text, (
        'The fixture must exercise the requested saved scan mode'
    )
    anchor = '_sequential_fit.reverse false\n'
    assert text.count(anchor) == 1 and '_sequential_fit.save_patterns ' not in text, (
        'The fixture must author the Save patterns choice exactly once'
    )
    choice = 'true' if save_patterns else 'false'
    analysis.write_text(text.replace(anchor, f'{anchor}_sequential_fit.save_patterns {choice}\n'))
    observed = files(project)
    for index in range(len(observed), count):
        os.link(observed[0], observed[0].with_name(f'additional-{index:04d}.dat'))
    assert len(files(project)) == count, 'The fixture must hold the declared number of scan files'
    return project


def project_files(root):
    files = {}
    for path in root.rglob('*'):
        name = path.relative_to(root).as_posix()
        # ADR-0057 retains the assistant's work report even for a refusal.
        if name in {'reports', 'reports/work-report.json'}:
            continue
        if path.is_dir():
            files[name] = None
        else:
            stat = path.stat()
            files[name] = (stat.st_size, stat.st_mtime_ns)
    return files


@pytest.mark.parametrize(
    ('mode', 'save_patterns', 'show_actions', 'refuses'),
    [
        pytest.param('independent', True, True, True, id='independent-save-shown'),
        pytest.param('independent', True, False, True, id='independent-save-hidden'),
        pytest.param('sequential', True, True, True, id='sequential-save-shown'),
        pytest.param('sequential', True, False, True, id='sequential-save-hidden'),
        pytest.param('joint', True, True, False, id='joint-save-shown'),
        pytest.param('independent', False, False, False, id='independent-no-save-hidden'),
    ],
)
def test_large_scan_pattern_export_requires_the_user_to_choose(
    tmp_path, mode, save_patterns, show_actions, refuses
):
    def prepare(root):
        shutil.rmtree(root)
        saved_scan(root, mode, save_patterns=save_patterns, count=501)

    actor = actor_in(
        tmp_path / 'scan-actor',
        [[tool_call('run_fit_sequence', 'fit-scan')]],
        show_actions=show_actions,
        prepare=prepare,
    )
    try:
        project = actor.folder / 'project'
        settings = qml(
            actor,
            '[Session.project.analysis.fittingMode, '
            'Session.project.analysis.sequentialFit.savePatterns, Session.assistant.showActions]',
        )
        assert settings == [mode, save_patterns, show_actions], (
            'The desktop must load the requested mode, pattern setting and action visibility'
        )
        before = project_files(project)
        initial = actor.last['ui']['fit_starts']
        actor.request(f'Fit the {mode} scan.')
        actor.until(
            lambda row: (
                row['ui']['fit_starts'] > initial
                or (
                    actor.trace.with_suffix('.sent.jsonl').exists()
                    and 'fit-scan' in replies(actor)
                )
            ),
            seconds=20,
            visible_progress=True,
        )
        if refuses:
            actor.until(lambda row: row['ui']['state'] == 'idle')
            assert actor.last['ui']['fit_starts'] == initial, (
                'The assistant must leave a large per-pattern export for the user to approve'
            )
            result = replies(actor)['fit-scan']
            assert not result['success'] and result['value']['status'] == 'refused', (
                'The assistant must explicitly refuse the fit before requesting any files'
            )
            message = result['value']['message']
            assert all(
                text in message
                for text in (
                    '501 CSV files',
                    'analysis/patterns/',
                    'press Fit',
                    'Continue',
                    'Fit without saving',
                )
            ), 'The refusal must give the output count and the actual manual choices'
            assert project_files(project) == before, (
                'A refused fit must leave every project input and fit output untouched'
            )
        else:
            assert actor.last['ui']['fit_starts'] == initial + 1, (
                'Joint and Save patterns off must admit the same large scan to the fit worker'
            )
            actor.command('cancel')
            actor.until(lambda row: row['ui']['state'] == 'idle', seconds=20)
    finally:
        actor.close()
