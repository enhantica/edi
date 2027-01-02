"""The external reference belongs to a nightly workflow, never the product or PR jobs."""

from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[3]


def test_isodistort_reference_is_scheduled_only():
    workflows = ROOT / '.github/workflows'
    assert not (workflows / 'isodistort.yml').exists(), (
        'The external reference belongs to the engine recipe schedule'
    )
    for path in workflows.glob('*.yml'):
        doc = yaml.safe_load(path.read_text())
        for job in doc.get('jobs', {}).values():
            assert 'isodistort.yml' not in job.get('uses', '') and not any(
                'workflow run isodistort' in step.get('run', '') for step in job.get('steps', [])
            ), 'No edi trigger can dispatch the retired reference workflow'


def test_magnetic_gui_decision_covers_modes_and_isotropy():
    path = ROOT / 'docs/dev/adrs/0078-magnetic-structures.md'
    text = path.read_text().lower()
    assert 'isotropy' in text and 'symmetry modes' in text, (
        'The GUI decision documents both the isotropy toggle and modes view'
    )
