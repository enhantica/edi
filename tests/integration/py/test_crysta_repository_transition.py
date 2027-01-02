"""The consumer keeps source identity separate from published SDK ownership."""

import ast
import os
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]


PRODUCERS = {'crysta-pin.yml', 'crysta-sdk.yml', 'crysta.yml', 'isodistort.yml'}


def workflows():
    return {
        path.name: yaml.safe_load(path.read_text())
        for path in (ROOT / '.github/workflows').glob('*.yml')
    }


def assert_consumer_only(documents):
    for document in documents.values():
        for job in document.get('jobs', {}).values():
            uses = job.get('uses', '')
            assert not any(name in uses for name in ('/' + producer for producer in PRODUCERS)), (
                'edi workflows cannot call a crysta build or test producer under any job name'
            )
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
                        'crysta_parts.py',
                        'crysta_findings.py',
                        'crysta_sdk_reuse.py',
                        'sdk_red_summary.py',
                        'crysta-browser-observers',
                    )
                ), 'edi workflows cannot build, test or dispatch the crysta producer'


def test_consumer_workflows_contain_no_crysta_producer():
    documents = workflows()
    assert not PRODUCERS.intersection(documents), 'edi no longer defines its own crysta producer'
    assert_consumer_only(documents)
    consumers = {
        name
        for name, document in documents.items()
        if any(
            job.get('uses') == './.github/workflows/crysta-archives.yml'
            for job in document.get('jobs', {}).values()
        )
    }
    assert consumers == {'ci.yml', 'coverage.yml', 'installers.yml', 'pages.yml'}, (
        'Each SDK-dependent edi workflow consumes the public release'
    )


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
