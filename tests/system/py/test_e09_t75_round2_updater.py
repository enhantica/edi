"""Crysta qualification and archive consumption follow separate workflow routes."""

from pathlib import Path

from tests.fixtures.e09_t75_workflow import load_workflow

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'


def test_pin_qualification_builds_only_when_needed_and_hands_on_the_same_commit():
    archive = load_workflow(WORKFLOWS / 'crysta-archives.yml')
    assert set(archive[True]) == {'workflow_call'}, (
        'Only an edi caller can select the release to consume'
    )
    resolver = archive['jobs']['resolve']
    step = next(
        step for step in resolver['steps'] if 'crysta_archives.py take' in step.get('run', '')
    )
    assert step['env']['SHA'] == '${{ inputs.crysta-sha }}' and (
        'crysta_archives.py take --sha "$SHA"' in step['run']
    ), 'The archive reader receives the source commit selected by its caller'
    assert not step.get('continue-on-error') and not step.get('if'), (
        'A missing release fails the archive job before the handoff'
    )
    assert not (WORKFLOWS / 'crysta-sdk-update.yml').exists(), (
        'Archive resolution has no parallel branch-mutating updater'
    )
