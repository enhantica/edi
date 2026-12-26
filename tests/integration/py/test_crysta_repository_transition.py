"""The consumer keeps source identity separate from published SDK ownership."""

import ast
import os
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]


# Only crysta-pin.yml compiles or tests crysta, through the two workflows it calls (ADR-0147).
PRODUCERS = {'crysta-pin.yml', 'crysta-sdk.yml', 'crysta.yml'}
# On Sundays the nightly asks for crysta's whole suite again at the commit dev pins (ADR-0147).
WEEKLY_REPEAT = 'gh workflow run crysta-pin.yml --repo "$REPO" --ref dev -f set=full -f again=true'


def workflows():
    return {
        path.name: yaml.safe_load(path.read_text())
        for path in (ROOT / '.github/workflows').glob('*.yml')
    }


def assert_consumer_only(documents):
    for document in documents.values():
        for job in document.get('jobs', {}).values():
            uses = job.get('uses', '')
            assert not any(
                name in uses
                for name in (
                    '/crysta.yml',
                    '/crysta-sdk.yml',
                    '/crysta-pin.yml',
                )
            ), 'edi workflows cannot call a crysta build or test producer under any job name'
            for step in job.get('steps', []):
                command = step.get('run', '')
                assert not any(
                    name in command
                    for name in (
                        'crysta_pin.py',
                        'crysta_tasks.py',
                        'crysta_pytest.py',
                        'crysta_tidy_part.py',
                        'sdk-pack',
                        'crysta-pin.yml',
                    )
                ), 'edi workflows cannot build, test or dispatch the crysta producer'


def test_consumer_workflows_contain_no_crysta_producer():
    documents = workflows()
    called = {
        name
        for name in PRODUCERS
        if any(
            job.get('uses', '').endswith('/' + name)
            for job in documents['crysta-pin.yml']['jobs'].values()
        )
    }
    assert called == PRODUCERS - {'crysta-pin.yml'}, (
        'crysta-pin.yml calls the build of the SDK and the tests of crysta'
    )
    asked = [
        (name, step)
        for name, document in documents.items()
        for job in document.get('jobs', {}).values()
        for step in job.get('steps', [])
        if WEEKLY_REPEAT in step.get('run', '')
    ]
    assert [name for name, _ in asked] == ['dev-nightly.yml'], (
        'Only the nightly asks for the weekly repeat of the tests of crysta'
    )
    ((_, step),) = asked
    step['run'] = step['run'].replace(WEEKLY_REPEAT, '', 1)
    assert_consumer_only({
        name: document for name, document in documents.items() if name not in PRODUCERS
    })


@pytest.mark.parametrize('producer', ['crysta.yml', 'crysta-sdk.yml', 'crysta-pin.yml'])
def test_producer_detection_follows_the_called_workflow(producer):
    documents = {
        'ci.yml': {'jobs': {'ordinary-check': {'uses': './.github/workflows/consumer.yml'}}}
    }
    assert_consumer_only(documents)
    documents['ci.yml']['jobs']['ordinary-check']['uses'] = './.github/workflows/' + producer
    with pytest.raises(AssertionError, match='cannot call'):
        assert_consumer_only(documents)


@pytest.mark.parametrize('source', ['crysta', 'crysta-private'])
def test_source_fetch_reports_the_organization_setting(source, tmp_path):
    result = subprocess.run(
        [sys.executable, str(ROOT / 'tools/ci/crysta_fetch.py'), '--source'],
        env={
            **os.environ,
            'GITHUB_REPOSITORY_OWNER': 'enhantica',
            'CRYSTA_SOURCE': source,
            'RUNNER_TEMP': str(tmp_path),
        },
        capture_output=True,
        text=True,
        check=False,
        timeout=5,
    )
    assert result.returncode == 0 and result.stdout.strip() == source, (
        'The source fetch probe prints CRYSTA_SOURCE before a public job receives credentials'
    )


def test_source_fetch_explains_a_missing_organization_setting(tmp_path):
    env = {key: value for key, value in os.environ.items() if key != 'CRYSTA_SOURCE'}
    env['GITHUB_REPOSITORY_OWNER'] = 'enhantica'
    result = subprocess.run(
        [sys.executable, str(ROOT / 'tools/ci/crysta_fetch.py'), '--source'],
        env={**env, 'RUNNER_TEMP': str(tmp_path)},
        capture_output=True,
        text=True,
        check=False,
        timeout=5,
    )
    assert result.returncode != 0 and 'CRYSTA_SOURCE' in result.stderr, (
        'A missing source setting refuses with its cause before any private checkout'
    )


def test_desk_sdk_fetch_has_the_shared_archive_reader():
    reader = ROOT / 'tools/ci/crysta_archives.py'
    assert reader.is_file(), 'The shared archive reader is required for anonymous desk downloads'


def test_private_source_address_is_resolved_from_the_setting():
    source = ast.parse((ROOT / 'tools/ci/crysta_fetch.py').read_text())
    literals = [
        node.value
        for node in ast.walk(source)
        if isinstance(node, ast.Constant) and isinstance(node.value, str)
    ]
    assert not any('enhantica/crysta' in value for value in literals), (
        'Source fetches read the organization setting through the rename and rollback'
    )
