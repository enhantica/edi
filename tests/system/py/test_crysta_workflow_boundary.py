"""The run-local SDK must come from the release of the workflow's selected pin."""

from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import load_workflow

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
ARCHIVE_CALL = './.github/workflows/crysta-archives.yml'


def _workflow(name):
    return load_workflow(WORKFLOWS / name)


@pytest.mark.parametrize('name', ['ci.yml', 'pages.yml', 'installers.yml', 'coverage.yml'])
def test_sdk_producer_is_called_with_one_explicit_crysta_subject(name):
    subject = _workflow('crysta-archives.yml')[True]['workflow_call']['inputs']['crysta-sha']
    assert subject['required'] and subject['type'] == 'string', (
        'Archive resolution requires the entire source commit selected by its caller'
    )
    job = _workflow(name)['jobs']['crysta-sdk']
    parent = 'changes' if name == 'ci.yml' else 'pin'
    output = 'crysta_sha' if name == 'ci.yml' else 'sha'
    assert (
        job['uses'] == ARCHIVE_CALL
        and job['needs'] == parent
        and job['with']['crysta-sha'] == ('${{ needs.' + parent + '.outputs.' + output + ' }}')
    ), f'{name} passes the selected commit without consulting a second pin'


def test_crysta_job_group_receives_subject_and_reports_it_in_each_job():
    job = _workflow('crysta-archives.yml')['jobs']['resolve']
    assert not job.get('environment') and not job.get('continue-on-error'), (
        'Public SDK acquisition does not use a private environment or ignore refusal'
    )
    route = [step for step in job['steps'] if 'crysta_archives.py take' in step.get('run', '')]
    assert len(route) == 1 and route[0]['env']['SHA'] == '${{ inputs.crysta-sha }}', (
        'One release read consumes the requested commit before any platform handoff'
    )


def test_skip_input_covers_files_the_edi_verification_reads():
    resolve = _workflow('crysta-archives.yml')['jobs']['resolve']
    choices = ('linux-64', 'osx-arm64', 'win-64', 'wasm32', 'linux-64-tsan')
    outputs = [
        step
        for step in resolve['steps']
        if step.get('uses', '').startswith('actions/upload-artifact@')
    ]
    assert len(outputs) == len(choices), 'Each supported platform has one checked handoff'
    for platform, step in zip(choices, outputs, strict=True):
        assert step['with']['name'] == f'edi-crysta-sdk-{platform}' and (
            step['with']['path'] == f'archives/{platform}'
            and step['with']['if-no-files-found'] == 'error'
            and not step.get('continue-on-error')
        ), f'{platform} can hand on only its checked archive files'
        expected = "contains(format(' {0} ', inputs.platforms), ' " + platform + " ')"
        assert step['if'] == expected, (
            'The upload guard matches a whole platform name, including the sanitizer suffix'
        )


def test_diagnostic_dispatch_is_a_distinct_non_pin_workflow():
    workflow = _workflow('crysta-archives.yml')
    assert set(workflow[True]) == {'workflow_call'}, (
        'A manual dispatch cannot use the archive workflow to qualify an unpinned commit'
    )
    assert set(workflow[True]['workflow_call']['inputs']) == {'crysta-sha', 'platforms'}, (
        'The caller selects the pin and platforms without an override to the release qualification'
    )
