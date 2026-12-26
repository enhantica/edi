"""development hub  unit 8: every CI consumer receives the same per-run resolution."""

from __future__ import annotations

import copy
import re
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import expanded_jobs, load_workflow, local_action_steps

ROOT = Path(__file__).resolve().parents[3]
SOURCE_SCOPE = '${{ env.CRYSTA_SOURCE }}'
SOURCE_OWNER = '${{ github.repository_owner }}'
APP_MINT_ACTION = 'actions/create-github-app-token@fee1f7d63c2ff003460e3d139729b119787bc349'
CONSUMERS = {
    'audit',
    'notebooks',
    'cli-native',
    'docs',
    'build-linux',
    'build-macos',
    'build-windows',
    'build-webassembly',
    'test-linux',
    'test-macos',
    'test-windows',
    'static-linux',
    'static-macos',
}


def source_edges(document):
    jobs = document['jobs']
    # The shared value is recognized by its dataflow (needs.<job>.outputs.<key>),
    # not by requiring one new job, environment variable, or output spelling.
    links = {}
    for name, job in jobs.items():
        text = '\n'.join(step.get('run', '') for step in job.get('steps', []))
        builds = name in CONSUMERS or bool(
            re.search(r'(?:build-crysta|core-build|app-build|crysta-consumer|git.*crysta)', text)
        )
        if not builds:
            continue
        edges = set(re.findall(r'needs\.([\w-]+)\.outputs\.([\w-]+)', yaml.safe_dump(job)))
        source = {
            (owner, key)
            for owner, key in edges
            if owner in jobs
            and key in jobs[owner].get('outputs', {})
            and jobs[owner]['outputs'][key] == '${{ steps.crysta-source.outputs.sha }}'
        }
        assert source, f' unit 8: CI dependency consumer {name} needs the shared crysta resolution'
        needs = job.get('needs', [])
        needs = [needs] if isinstance(needs, str) else needs
        assert all(owner in needs for owner, _ in source), (
            f' unit 8: consumer {name} must wait for its source-resolution producer'
        )
        links[name] = source
    assert links.keys() >= CONSUMERS, (
        ' unit 8: retain every existing CI consumer in the source sweep'
    )
    common = set.intersection(*links.values())
    assert len(common) == 1, (
        ' unit 8: all consumers must receive one per-run crysta source identity'
    )
    return links


def test_every_ci_consumer_uses_one_shared_crysta_resolution():
    document = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())
    source_edges(document)


def crysta_token_permissions(document, root=ROOT):
    """Inspect every App token minted for crysta, including future jobs."""
    found = []
    for name, job in expanded_jobs(document, root):
        for step in local_action_steps(job.get('steps', []), root):
            if not str(step.get('uses', '')).startswith('actions/create-github-app-token@'):
                continue
            assert step['uses'] == APP_MINT_ACTION, (
                f'App token step {name} must use the reviewed fixed commit'
            )
            inputs = step.get('with', {})
            scope = inputs.get('repositories')
            assert isinstance(scope, (str, list)) and scope, (
                f' unit 8: App token step {name} must name its repository scope'
            )
            if scope == SOURCE_SCOPE:
                repositories = [scope]
            else:
                repositories = (
                    scope if isinstance(scope, list) else scope.replace(',', ' ').split()
                )
            assert repositories, f'App token step {name} must name its repository scope'
            assert all(
                isinstance(repo, str) and repo and (repo == SOURCE_SCOPE or '${{' not in repo)
                for repo in repositories
            ), f'App token step {name} has an unprovable repository scope'
            assert 'crysta' not in repositories, (
                f'App token step {name} must select the source through CRYSTA_SOURCE'
            )
            if SOURCE_SCOPE not in repositories:
                continue
            assert repositories == [SOURCE_SCOPE], (
                f'App token step {name} must name only the configured source repository'
            )
            assert inputs.get('owner') == SOURCE_OWNER, (
                f'App token step {name} must use the workflow repository owner'
            )
            requested = {
                key: value for key, value in inputs.items() if key.startswith('permission-')
            }
            assert requested == {'permission-contents': 'read'}, (
                f' unit 8: crysta token step {name}/{step.get("name", "unnamed")} '
                'may request only contents:read for the shared SDK source checkout'
            )
            found.append((name, step))
    assert found, ' unit 8: CI must mint a contents:read token for crysta'
    return found


def test_crysta_app_tokens_request_only_contents_read():
    # The contents-only grant applies to the token inside each actual source-action call.
    document = load_workflow(ROOT / '.github/workflows/ci.yml')
    assert document['env']['CRYSTA_SOURCE'] == '${{ vars.CRYSTA_SOURCE }}', (
        'CI takes the source repository from the organization setting'
    )
    crysta_token_permissions(document)


@pytest.mark.parametrize(
    'extra',
    [
        {'permission-pull-requests': 'read'},
        {'permission-actions': 'read'},
        {'permission-actions': 'write'},
        {'permission-contents': 'write'},
        {'permission-contents': None},
    ],
)
def test_crysta_token_permission_counterfactuals(tmp_path, extra):
    step = {
        'name': 'Select crysta',
        'uses': APP_MINT_ACTION,
        'with': {
            'owner': SOURCE_OWNER,
            'repositories': SOURCE_SCOPE,
            'permission-contents': 'read',
            **extra,
        },
    }
    action = tmp_path / 'actions/source/action.yml'
    action.parent.mkdir(parents=True)
    action.write_text(yaml.safe_dump({'runs': {'using': 'composite', 'steps': [step]}}))
    for entry in (step, {'uses': './actions/source'}):
        document = {'jobs': {'future-source': {'steps': [entry]}}}
        with pytest.raises(AssertionError, match='may request only contents:read'):
            crysta_token_permissions(document, tmp_path)


def test_source_sweep_catches_a_new_consumer_bypassing_resolution():
    # Independent positive control plus a future-reader escape: the sweep must
    # discover a newly added fetching job, not only today's named consumers.
    producer = {
        'outputs': {'sha': '${{ steps.crysta-source.outputs.sha }}'},
        'steps': [{'id': 'crysta-source', 'run': 'resolve-crysta-source'}],
    }
    consumer = {
        'needs': ['source'],
        'env': {'CRYSTA_CI_SHA': '${{ needs.source.outputs.sha }}'},
        'steps': [{'run': 'pixi run core-build'}],
    }
    document = {
        'jobs': {'source': producer, **{name: copy.deepcopy(consumer) for name in CONSUMERS}}
    }
    source_edges(document)
    document['jobs']['future-consumer'] = {
        'steps': [{'run': 'git clone https://github.com/enhantica/c' + 'rysta'}]
    }
    with pytest.raises(AssertionError, match='future-consumer'):
        source_edges(document)
