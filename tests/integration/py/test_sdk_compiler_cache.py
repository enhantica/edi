"""Failed qualification preserves compiled objects without promoting an unqualified SDK."""

import copy
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import active

ROOT = Path(__file__).resolve().parents[3]
STORE = './.github/actions/store'
OBJECTS = '${{ runner.temp }}/crysta-ccache'


SAVE_CONDITION_DAMAGE = {
    'dev-only': ("github.event_name == 'pull_request' &&", 'false &&'),
    'every-platform': (" && matrix.platform == 'linux-64'", ''),
    'every-branch': (" && github.ref == 'refs/heads/dev'", ''),
    'finished-only': ('always()', '!cancelled()'),
}


def archive_job():
    path = ROOT / '.github/workflows/crysta-archives.yml'
    return yaml.safe_load(path.read_text())['jobs']['resolve']


def test_compiler_cache_survives_failed_qualification_and_refuses_missing_or_wrong_save():
    job = archive_job()
    assert not any('actions/cache' in step.get('uses', '') for step in job['steps']), (
        'A failed public download cannot save or reuse compiler objects'
    )


def test_selected_windows_bootstrap_uses_ninja_and_wrapper_keeps_other_callers_default():
    setup = yaml.safe_load((ROOT / '.github/actions/setup-pixi/action.yml').read_text())
    assert not any('CMAKE_GENERATOR' in step.get('run', '') for step in setup['runs']['steps']), (
        'The shared host installer does not switch other callers to a different generator'
    )
    assert not any('CMAKE_GENERATOR' in step.get('run', '') for step in archive_job()['steps']), (
        'A public archive request has no Windows compiler bootstrap'
    )


def test_failed_native_observations_are_retained_without_promoting_an_sdk():
    steps = archive_job()['steps']
    for step in steps:
        if step.get('uses', '').startswith('actions/upload-artifact@'):
            assert 'failure()' not in step.get('if', '') and (
                step['with'].get('if-no-files-found') == 'error'
            ), 'An unsuccessful release read cannot promote an incomplete SDK'


def installer_cache_boundary(job):
    steps = job['steps']
    restore = next(step for step in steps if step.get('id') == 'compiler-cache')
    save = next(step for step in steps if step.get('name') == 'Save installer compiler objects')
    build = next(
        step
        for step in steps
        if step.get('name') == 'Build desktop bundle and CLI with the qualified SDK'
    )
    assert restore['uses'] == 'actions/cache/restore@v4', (
        'Installer cache identity and failure diagnostics remain unconditional.'
    )
    assert save['uses'] == STORE and save['with']['ccache'] == (
        'pixi run --manifest-path tools/installer/pixi.toml python'
    ), 'The installer save inspects objects using its locked compiler environment'
    assert {key: save['with'][key] for key in ('path', 'key')} == {
        key: restore['with'][key] for key in ('path', 'key')
    }, 'Installer cache identity and failure diagnostics remain unconditional.'
    assert steps.index(restore) < steps.index(build) < steps.index(save), (
        'Installer cache identity and failure diagnostics remain unconditional.'
    )
    for outcome, cancelled in [
        ('success', False),
        ('failure', False),
        ('skipped', False),
        ('success', True),
    ]:
        for event, ref, may_save in (
            ('push', 'refs/heads/dev', True),
            ('workflow_dispatch', 'refs/heads/dev', True),
            ('push', 'refs/heads/main', True),
            ('workflow_dispatch', 'refs/heads/main', True),
            ('workflow_dispatch', 'refs/heads/candidate', False),
            ('pull_request', 'refs/heads/dev', False),
            ('pull_request', 'refs/heads/main', False),
            ('pull_request', 'refs/pull/42/merge', False),
        ):
            assert active(
                save,
                event,
                ref=ref,
                outputs={('compiler-cache', 'outcome'): outcome},
                states={'qualification': 'failure'},
                cancelled=cancelled,
            ) is (may_save and outcome == 'success' and not cancelled), (
                f'{event} on {ref}: only a dev or main branch run with restored objects '
                'retains installer compiler objects after failure'
            )


def test_installer_preserves_objects_after_failure_with_the_same_explicit_cache_boundary():
    document = yaml.safe_load((ROOT / '.github/workflows/installers.yml').read_text())
    job = next(
        job
        for job in document['jobs'].values()
        if any(
            step.get('name') == 'Build desktop bundle and CLI with the qualified SDK'
            for step in job.get('steps', [])
        )
    )
    installer_cache_boundary(job)
    for defect in ('success-only', 'unconditional', 'wrong-key', 'before-build', 'dev-only'):
        damaged = copy.deepcopy(job)
        save = next(
            step
            for step in damaged['steps']
            if step.get('name') == 'Save installer compiler objects'
        )
        if defect == 'success-only':
            save['if'] = 'success()'
        elif defect == 'unconditional':
            save['if'] = '!cancelled()'
        elif defect == 'wrong-key':
            save['with']['key'] = 'foreign-objects'
        elif defect == 'dev-only':
            save['if'] = save['if'].replace(" || github.ref == 'refs/heads/main'", '')
        else:
            damaged['steps'].remove(save)
            damaged['steps'].insert(0, save)
        with pytest.raises(AssertionError):
            installer_cache_boundary(damaged)


def test_failed_sdk_pack_reports_cache_stats_then_keeps_its_failure():
    step = next(s for s in archive_job()['steps'] if 'crysta_archives.py take' in s.get('run', ''))
    shell_commands = step['run'].strip().splitlines()
    assert shell_commands[-1].startswith('python3 tools/ci/crysta_archives.py take ') and (
        '|| true' not in shell_commands[-1] and not step.get('continue-on-error')
    ), 'The job preserves the failure of the archive reader'
