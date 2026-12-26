"""The external reference belongs to a nightly workflow, never the product or PR jobs."""

from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import active

ROOT = Path(__file__).resolve().parents[3]


def test_isodistort_reference_is_scheduled_only():
    workflows = ROOT / '.github/workflows'
    reference = 'isodistort.yml'
    caller = 'crysta-pin.yml'
    reference_workflow = yaml.load((workflows / reference).read_text(), Loader=yaml.BaseLoader)
    pin_workflow = yaml.load((workflows / caller).read_text(), Loader=yaml.BaseLoader)
    assert set(reference_workflow['on']) == {'workflow_call'}, (
        'The independent reference can start only through a reusable workflow call'
    )
    assert any(row.get('cron') for row in pin_workflow['on']['schedule']), (
        'The crysta pin workflow owns the daily reference schedule'
    )
    target = f'./.github/workflows/{reference}'
    jobs = [job for job in pin_workflow['jobs'].values() if job.get('uses') == target]
    assert len(jobs) == 1 and active(jobs[0], 'schedule'), (
        'Exactly one pin job calls the live reference on the nightly clock'
    )
    assert all(
        not active(jobs[0], event) for event in ('pull_request', 'push', 'workflow_dispatch')
    ), 'PR, push and manual pin events never start live reference traffic'
    for path in workflows.glob('*.yml'):
        if path.name != caller:
            assert reference not in path.read_text(), (
                'Only the nightly pin workflow can dispatch the live reference'
            )


def test_magnetic_gui_decision_covers_modes_and_isotropy():
    path = ROOT / 'docs/dev/adrs/0078-magnetic-structures.md'
    text = path.read_text().lower()
    assert 'isotropy' in text and 'symmetry modes' in text, (
        'The GUI decision documents both the isotropy toggle and modes view'
    )
