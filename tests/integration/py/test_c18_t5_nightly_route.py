"""The external reference belongs to a nightly workflow, never the product or PR jobs."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]


def test_isodistort_reference_is_scheduled_only():
    workflow = ROOT / '.github/workflows/isodistort.yml'
    assert workflow.is_file(), 'The reference comparison has its own declared nightly workflow'
    text = workflow.read_text()
    assert 'schedule:' in text and 'cron:' in text, (
        'The independent reference workflow has a daily schedule'
    )
    assert 'pull_request:' not in text and 'push:' not in text, (
        'Normal PR and push events never start live reference traffic'
    )
    for name in ('crysta.yml', 'ci.yml'):
        path = workflow.parent / name
        if path.exists():
            assert 'isodistort.yml' not in path.read_text(), (
                'Ordinary CI workflows never dispatch the live reference workflow'
            )


def test_magnetic_gui_decision_covers_modes_and_isotropy():
    path = ROOT / 'docs/dev/adrs/0078-magnetic-structures.md'
    text = path.read_text().lower()
    assert 'isotropy' in text and 'symmetry modes' in text, (
        'The GUI decision documents both the isotropy toggle and modes view'
    )
