"""Reusable SDK jobs retain visible runner and credential boundaries."""

from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import expanded_jobs
from tests.integration.py.ci_runner_contract import self_hosted_runners

ROOT = Path(__file__).resolve().parents[3]


def test_actual_shared_sdk_exposes_all_platform_runners_and_only_source_read_scope():
    job = {'uses': './.github/workflows/crysta-archives.yml'}
    workflow = yaml.safe_load((ROOT / job['uses']).read_text())
    assert workflow['permissions'] == {'contents': 'read'}, (
        'The public archive workflow uses only a read token'
    )
    expanded = expanded_jobs({'jobs': {'sdk': job}}, ROOT)
    assert [name for name, _ in expanded] == ['sdk', 'sdk/resolve'], (
        'The reusable workflow expands to one public resolver'
    )
    assert {tuple(row) for row in self_hosted_runners(job)} == {
        ('github-hosted', 'Linux', 'X64')
    }, 'All platforms are taken by a single hosted Linux download job'
    steps = dict(expanded)['sdk/resolve']['steps']
    assert not any(
        'crysta-source' in step.get('uses', '') or 'secrets.' in str(step) for step in steps
    ), 'Archive resolution needs no private source token'


@pytest.mark.parametrize('damage', ['remote', 'missing', 'cycle', 'malformed'])
def test_unproved_reusable_workflow_cannot_hide_jobs(tmp_path, damage):
    reference = './.github/workflows/child.yml'
    child = tmp_path / reference
    child.parent.mkdir(parents=True)
    child.write_text(yaml.safe_dump({'jobs': {'runner': {'runs-on': 'ubuntu-24.04'}}}))
    if damage == 'remote':
        reference = 'outside/other/.github/workflows/child.yml@main'
    elif damage == 'missing':
        child.unlink()
    elif damage == 'cycle':
        child.write_text(yaml.safe_dump({'jobs': {'again': {'uses': reference}}}))
    else:
        child.write_text('jobs: []\n')
    with pytest.raises(AssertionError):
        expanded_jobs({'jobs': {'sdk': {'uses': reference}}}, tmp_path)
