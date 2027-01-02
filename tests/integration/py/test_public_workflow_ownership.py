"""Reviewed local producers and exact component transports retain publication ownership."""

import copy

import pytest

from tests.system.py import test_e04_t12_public_release as policy


@pytest.mark.parametrize('damage', ['other-local', 'remote', 'missing-producer', 'not-callable'])
def test_reusable_workflow_allowance_refuses_unknown_or_missing_ownership(damage):
    documents = policy.workflows()
    baseline = set(policy.public_token_findings(documents))
    assert not any('unreviewed reusable workflow' in finding for finding in baseline), (
        'All reusable workflows have a reviewed owner before a mutation'
    )
    for caller, name, producer in (
        ('ci.yml', 'crysta-sdk', 'crysta-archives.yml'),
        ('coverage.yml', 'crysta-sdk', 'crysta-archives.yml'),
        ('dev-nightly.yml', 'focused-replay', 'focused-replay.yml'),
    ):
        changed = copy.deepcopy(documents)
        if damage == 'missing-producer':
            changed = [(filename, doc) for filename, doc in changed if filename != producer]
        elif damage == 'not-callable':
            target = next(doc for filename, doc in changed if filename == producer)
            target['on'].pop('workflow_call')
        else:
            job = next(doc for filename, doc in changed if filename == caller)['jobs'][name]
            job['uses'] = (
                './.github/workflows/other.yml'
                if damage == 'other-local'
                else f'enhantica/edi/.github/workflows/{producer}@main'
            )
        assert f'{caller}:{name}:unreviewed reusable workflow' in (
            set(policy.public_token_findings(changed)) - baseline
        ), 'Local producer allowances refuse remote, absent, uncallable and unrelated workflows'


def test_multiline_crysta_guard_retains_the_fork_boundary():
    job = dict(policy.workflows())['crysta-archives.yml']['jobs']['resolve']
    guard = job['if'].replace(' && (', ' && (\n', 1)
    assert policy.nonfork(guard), 'Line breaks in the full Crysta guard preserve its protection'
    authenticated = (
        "github.event_name != 'pull_request' || "
        '(github.event.pull_request.head.repo.full_name == github.repository && '
        'github.event.pull_request.head.repo.fork == false)'
    )
    relaxed = guard.replace(authenticated, "github.event_name != 'pull_request' || true", 1)
    assert relaxed != guard, 'The control removes the guarded pull-request alternative'
    assert not policy.nonfork(relaxed), 'A multiline guard still refuses unrestricted PR access'


@pytest.mark.parametrize(
    'damage', ['needs', 'artifact', 'foreign-run', 'optional', 'comment-only']
)
def test_each_component_publication_refuses_a_foreign_or_bypassed_transport(damage):
    baseline = dict(policy.workflows())['pages.yml']
    for component, artifact, incoming in [
        ('docs', 'pages-docs', 'documentation'),
        ('wasm', 'pages-webapp', 'webapp'),
    ]:
        policy.pages_component_boundary(baseline, component, component, artifact, incoming)
        changed = copy.deepcopy(baseline)
        job = changed['jobs']['publish-' + component]
        download = next(
            step for step in job['steps'] if 'actions/download-artifact@' in step.get('uses', '')
        )
        if damage == 'needs':
            job['needs'] = 'unrelated-build'
        elif damage == 'artifact':
            download['with']['name'] = 'foreign-component'
        elif damage == 'foreign-run':
            download['with']['run-id'] = 'other-run'
        elif damage == 'optional':
            download['continue-on-error'] = True
        else:
            placement = next(
                step for step in job['steps'] if 'tools/ci/pages_update.py' in step.get('run', '')
            )
            placement['run'] = '\n'.join('# ' + line for line in placement['run'].splitlines())
        with pytest.raises(AssertionError):
            policy.pages_component_boundary(changed, component, component, artifact, incoming)
