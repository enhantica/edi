"""Crysta qualification and archive consumption follow separate workflow routes."""

from pathlib import Path

from tests.fixtures.e09_t75_workflow import active, load_workflow

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'


def test_pin_qualification_builds_only_when_needed_and_hands_on_the_same_commit():
    pin = load_workflow(WORKFLOWS / 'crysta-pin.yml')['jobs']
    build = pin['crysta-sdk']
    suite = pin['crysta']
    qualify = pin['qualification']
    sha = '${{ needs.pin.outputs.sha }}'
    assert build['uses'] == './.github/workflows/crysta-sdk.yml' and (
        build['needs'] == suite['needs'] == 'pin'
        and build['with']['crysta-sha'] == suite['with']['crysta-sha'] == sha
    ), 'Archive production and the crysta suite consume the same resolved commit'
    assert set(qualify['needs']) == {'pin', 'crysta-sdk', 'crysta'}, (
        'Qualification accounts for both production and the suite'
    )
    for run in ('true', 'false'):
        bindings = {'needs.pin.outputs.run': run, 'needs.pin.outputs.set': 'linux'}
        assert all(
            active(job, 'pull_request', bindings=bindings) is (run == 'true')
            for job in (build, suite, qualify)
        ), 'A previously qualified Linux pin needs no new build, suite or qualification'
    consumer = load_workflow(WORKFLOWS / 'crysta-archives.yml')['jobs']['resolve']['steps']
    assert any(
        'crysta_archives.py take --sha "$SHA"' in step.get('run', '') for step in consumer
    ), 'The consumer workflow takes the named pin archive from its producer'
    assert not (WORKFLOWS / 'crysta-sdk-update.yml').exists(), (
        'Archive qualification has no parallel branch-mutating updater'
    )
