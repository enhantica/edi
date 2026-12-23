# SPDX-License-Identifier: BSD-3-Clause
"""Refuse a GitHub Copilot account that only the runtime's auth status contradicts."""

import os

import pytest

from tests.integration.app import test_provider_runtime as provider_runtime

# The runtime's server mode answers the auth status. Every other launch is the conversation's own
# process, which gets no scenario here and so names the selected login on github.com.
ONLY_SERVER_MODE = (
    'case " $* " in\n'
    '*" --headless "*) ;;\n'
    "*) export EDI_PROVIDER_TEST_SCENARIO='' ;;\n"
    'esac\n'
)


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
@pytest.mark.parametrize(
    ('scenario', 'reported'),
    [
        ('wrong-login', ('different-user', 'https://github.com')),
        ('wrong-host', ('selected-user', 'https://other.ghe.com')),
    ],
)
def test_copilot_refuses_an_account_only_the_auth_status_contradicts(
    tmp_path, monkeypatch, scenario, reported
):
    stage_install = provider_runtime.stage_install

    def stage_with_differing_status(*args, **options):
        probe, executable = stage_install(*args, **options)
        script = executable.read_text(encoding='utf-8')
        assert script.count('\nexec ') == 1, 'The launcher must start the peer in one place'
        executable.write_text(
            script.replace('\nexec ', f'\n{ONLY_SERVER_MODE}exec '), encoding='utf-8'
        )
        return probe, executable

    monkeypatch.setattr(provider_runtime, 'stage_install', stage_with_differing_status)
    # The desktop probe checks that the refusal names the differing login or host.
    rows, _ = provider_runtime.run_probe(tmp_path, 'copilot', scenario=scenario)
    (identity,) = [row for row in rows if row['event'] == 'copilot-identity']
    assert (identity['login'], identity['host']) == ('selected-user', 'github.com'), (
        "The conversation's own readback must name the selected account"
    )
    (status,) = [row for row in rows if row['event'] == 'copilot-auth-status']
    assert (status['login'], status['host']) == reported, (
        'Only the auth status must name the other login or host'
    )
    assert not any(row['event'] in {'prompt', 'mcp-reply'} for row in rows), (
        'An account that fails the live proof must receive no prompt or tool call'
    )
