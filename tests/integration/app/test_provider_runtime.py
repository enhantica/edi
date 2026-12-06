# SPDX-License-Identifier: BSD-3-Clause
"""Run the desktop session with offline Claude and GitHub Copilot peers."""

import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tomllib
import uuid
from pathlib import Path

import pytest

from tests.fixtures.assistant_providers.wire_peer import CLAUDE_KEY, CREDENTIALS, KEY_SENTINEL

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/assistant_providers/wire_peer.py'
BINARIES = ROOT / 'build/app/app'
PROBE = BINARIES / 'edi_assistant_ui_tests'
GUARD = BINARIES / 'edi_assistant_guard'
BUILTIN_TOOLS = {
    'agent',
    'bash',
    'edit',
    'glob',
    'grep',
    'powershell',
    'read',
    'shell',
    'terminal',
    'webfetch',
    'websearch',
    'web_fetch',
    'web_search',
    'write',
}
TOOL_PREFIX = {'claude': 'mcp__edi__', 'copilot': 'edi-'}
CODEX_ONLY_TOOLS = {'request_user_input_async'}
WEB_TOOLS = {
    'claude': {'webfetch', 'websearch'},
    'copilot': {'web_fetch'},
}


def stage_install(tmp_path, provider, receipt, scenario, *, probe=PROBE, replay=None):
    install = tmp_path / 'install'
    binaries = install / 'bin'
    binaries.mkdir(parents=True)
    for binary in (probe, GUARD):
        try:
            os.link(binary, binaries / binary.name)
        except OSError:
            shutil.copy2(binary, binaries / binary.name)
    runtime = install / 'libexec/edi' / provider
    runtime.mkdir(parents=True)
    pin = ROOT / 'tools/deps' / f'{provider}-runtime/pixi.toml'
    metadata = tomllib.loads(pin.read_text(encoding='utf-8'))
    (runtime / 'edi-runtime.json').write_text(
        json.dumps({
            'runtime': provider,
            'version': metadata['package']['version'],
            'entrypoint': provider,
        }),
        encoding='utf-8',
    )
    executable = runtime / provider
    launcher = ' '.join(map(shlex.quote, [sys.executable, str(FIXTURE), provider]))
    replay_export = (
        f'export EDI_PROVIDER_TEST_REPLAY={shlex.quote(str(replay))}\n' if replay else ''
    )
    executable.write_text(
        '#!/bin/sh\n'
        f'export EDI_PROVIDER_TEST_RECEIPT={shlex.quote(str(receipt))}\n'
        f'export EDI_PROVIDER_TEST_SCENARIO={shlex.quote(scenario)}\n'
        f'export EDI_PROVIDER_TEST_GUARD={shlex.quote(str(binaries / GUARD.name))}\n'
        f'{replay_export}'
        f'exec {launcher} "$@"\n',
        encoding='utf-8',
    )
    executable.chmod(0o700)
    return binaries / probe.name, executable


def write_case(tmp_path, provider, mismatch, credential, scenario, receipt):
    sample = tmp_path / 'sample.txt'
    sample.write_text('xxvisibleyy', encoding='utf-8')
    files = [str(sample)]
    if scenario in {'attach-after-connect', 'refused-open'}:
        second = tmp_path / 'second.txt'
        second.write_text('additional context', encoding='utf-8')
        files.append(str(second))
    identity = 'selected@example.invalid' if provider == 'claude' else 'selected-user'
    other = 'other@example.invalid' if provider == 'claude' else 'other-user'
    account_id, other_id = (str(uuid.uuid4()) for _ in range(2))
    case = tmp_path / 'case.json'
    case.write_text(
        json.dumps({
            'provider': provider,
            'account': {
                'id': account_id,
                'provider': provider,
                'email': identity,
                'plan': 'pro',
                'host': 'github.com',
            },
            'runtimeEmail': 'different@example.invalid' if mismatch else identity,
            'otherId': other_id,
            'otherLogin': other,
            'mismatch': mismatch,
            'credential': credential,
            'scenario': scenario,
            'file': str(sample),
            'files': files,
            'runtimeReceipt': str(receipt),
        }),
        encoding='utf-8',
    )
    return case, account_id, other_id


def run_probe(tmp_path, provider, *, mismatch=False, credential=False, scenario=''):
    assert PROBE.is_file() and GUARD.is_file(), (
        'The provider check requires the desktop assistant UI test and guard from this build'
    )
    receipt = tmp_path / 'wire.jsonl'
    case, account_id, other_id = write_case(
        tmp_path, provider, mismatch, credential, scenario, receipt
    )
    probe, _ = stage_install(tmp_path, provider, receipt, scenario)
    home = tmp_path / 'home'
    home.mkdir()
    config = home / '.config/gh'
    config.mkdir(parents=True)
    (config / 'hosts.yml').write_text('github.com:\n  user: inherited-user\n', encoding='utf-8')

    env = {
        key: os.environ[key] for key in ('LD_LIBRARY_PATH', 'QT_PLUGIN_PATH') if key in os.environ
    }
    if provider == 'copilot':
        env.update(dict.fromkeys(CREDENTIALS, 'inherited-offline-sentinel'))
    elif credential:
        env[CLAUDE_KEY] = KEY_SENTINEL
    env.update({
        'HOME': str(home),
        'PATH': str(tmp_path),
        'XDG_CONFIG_HOME': str(home / '.config'),
        'XDG_DATA_HOME': str(home / '.data'),
        'XDG_CACHE_HOME': str(home / '.cache'),
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
        'EDI_ONLINE_SOURCES': ';'.join(
            f'{name}={(ROOT / "tests/fixtures/online_sources" / folder).as_uri()}/'
            for name, folder in (('cod', 'cod'), ('easydiffraction', 'easydiffraction'))
        ),
        'EDI_PROVIDER_TEST_CASE': str(case),
    })
    result = subprocess.run(
        [str(probe), 'accountTurn'],
        env=env,
        capture_output=True,
        text=True,
        check=False,
        timeout=12,
    )
    (tmp_path / 'desktop.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    assert result.returncode == 0, (
        f'The {provider} desktop account journey must complete ({scenario or "tool turn"}).\n'
        + result.stdout
        + result.stderr
    )
    assert receipt.is_file(), 'The desktop probe must reach the selected real runtime launch path'
    rows = [json.loads(line) for line in receipt.read_text(encoding='utf-8').splitlines()]
    expected_homes = {(provider, account_id)}
    if provider == 'claude' and not (mismatch or credential or scenario == 'refused-open'):
        expected_homes.add((provider, other_id))
    return rows, check_launches(rows, home, (provider, account_id), expected_homes)


def check_launches(rows, home, selected_home, expected_homes):
    launches = [row for row in rows if row['event'] == 'launch']
    assert launches, 'The offline peer must record the runtime launches'
    homes = [Path(row['home']).parts[-2:] for row in launches]
    assert homes[0] == selected_home and set(homes) == expected_homes, (
        'Each login must stay in the selected home and a switch must reach the other home'
    )
    assert all(Path(row['home']).is_relative_to(home) for row in launches), (
        'Account homes must live in the isolated application data directory'
    )
    if selected_home[0] == 'copilot':
        assert all(not row['credentials'] for row in launches), (
            'Copilot must receive no inherited credential or account-routing variable'
        )
    return launches


def check_skill_copies(turns, provider, tool_names):
    root = ROOT / 'data/assistant/skills'
    source = {
        path.relative_to(root).as_posix(): path.read_bytes()
        for declaration in root.glob('*/SKILL.md')
        for path in declaration.parent.rglob('*')
        if path.is_file()
    }
    prefix = TOOL_PREFIX[provider].encode()
    spellings = {name.encode(): prefix + name.encode() for name in tool_names - {'research'}}
    # ADR-0108 §7 spells whole edi tool names in markdown. ADR-0124 reserves backticked research
    # for the tool and keeps ordinary prose. Companion scripts are copied as bytes.
    provider_copy = {
        path: re.sub(rb'[\w-]+', lambda token: spellings.get(token[0], token[0]), raw).replace(
            b'`research`', b'`' + prefix + b'research`'
        )
        if path.endswith('.md')
        else raw
        for path, raw in source.items()
    }
    assert source and provider_copy != source, (
        'The bundled skill corpus must exercise the provider spelling with at least one edi tool'
    )
    expected = {
        'chatgpt_skill_files': {path: raw.hex() for path, raw in source.items()},
        'skill_files': {path: raw.hex() for path, raw in provider_copy.items()},
    }
    for turn in turns:
        for role, files in expected.items():
            observed = turn[role]
            different = sorted(
                path
                for path in files.keys() | observed.keys()
                if files.get(path) != observed.get(path)
            )
            assert not different, (
                'ChatGPT must retain the original skill files and other providers must get '
                f'exactly the approved files with their tool names rewritten. {role}: {different}'
            )


def check_instructions(instructions, provider, tool_names):
    prefix = TOOL_PREFIX[provider]
    instructions = re.sub(r'https?://[^\s)>]+', '', instructions)
    tokens = set(re.findall(r'[\w-]+', instructions))
    qualified = set(re.findall(r'(?<![\w-])(?:mcp__\w+?__|edi[-/])\w+', instructions))
    explicit_tools = set(re.findall(r'`([\w-]+)`|\b([\w-]+) tool\b', instructions))
    assert f'{prefix}request_user_input' in tokens, (
        'The instructions must name the actual question card tool for this provider'
    )
    assert qualified <= {prefix + name for name in tool_names}, (
        'Every qualified tool reference in runtime instructions must resolve in its MCP catalogue'
    )
    named_tools = {quoted or described for quoted, described in explicit_tools}
    unavailable = sorted((named_tools & tool_names) | (tokens & CODEX_ONLY_TOOLS))
    assert not unavailable, (
        f'Runtime instructions must omit bare edi names and ChatGPT-only tools: {unavailable}'
    )
    assert not (BUILTIN_TOOLS - WEB_TOOLS[provider]).intersection(
        (quoted or described).lower() for quoted, described in explicit_tools
    ), 'The instructions must omit every built-in outside the provider web-read allowlist'
    assert 'cannot search the web or open web pages' not in instructions, (
        'The session guidance must permit the documented read-only web capabilities'
    )
    assert not re.search(
        r'questions cannot be asked here|not offered[^.]*\bstop\b', instructions, re.IGNORECASE
    ), 'Instructions must keep the question card available without a missing-tool stop clause'


def probe_tool_catalogue(tmp_path, provider):
    rows, launches = run_probe(tmp_path, provider)
    stream_flag = '--output-format' if provider == 'claude' else '--acp'
    turns = [row for row in launches if stream_flag in row['argv']]
    assert turns, 'The app must launch the requested runtime in its documented streaming mode'
    configs = [row['names'] for row in rows if row['event'] == 'mcp-config']
    assert configs and all(names == ['edi'] for names in configs), (
        'The runtime must receive edi as its sole MCP server'
    )
    catalogues = [row['names'] for row in rows if row['event'] == 'mcp-tools']
    assert catalogues and all('read_selected_file' in names for names in catalogues), (
        'The runtime must discover the selected-file tool through MCP'
    )
    assert all(
        not BUILTIN_TOOLS.intersection(name.lower() for name in names) for names in catalogues
    ), 'The tool catalogue must contain no shell, file, web or agent built-ins'
    tool_names = set(catalogues[0])
    assert all(set(names) == tool_names for names in catalogues), (
        'Every MCP connection must expose the same approved edi tool catalogue'
    )
    return rows, turns, catalogues


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
def test_copilot_shows_edi_tool_reply_after_account_readback(tmp_path):
    rows, turns, catalogues = probe_tool_catalogue(tmp_path, 'copilot')
    for turn in turns:
        argv = turn['argv']
        assert {'--no-auto-update', '--available-tools'} <= set(argv), (
            'Copilot must disable updates and expose an explicit closed tool list'
        )
        assert not {'--allow-all', '--yolo'}.intersection(argv), (
            'Copilot must never be started with a blanket permission grant'
        )
        allowed = {argv[index + 1] for index, arg in enumerate(argv[:-1]) if arg == '--allow-tool'}
        available = set(argv[argv.index('--available-tools') + 1].split(','))
        assert 'web_fetch' in available, (
            'ADR-0124 Copilot offers read-only web fetch pending qualification of GitHub search'
        )
        assert '--disable-builtin-mcps' in argv, (
            'Unqualified built-in MCP servers stay disabled on the Copilot conversation route'
        )
        assert allowed == {'skill', 'edi', 'web_fetch'}, (
            'Copilot pre-allows exactly edi, skills and the qualified read-only web fetch'
        )
        assert turn['gh_config_empty'], 'Copilot must not see an inherited gh login'
        assert any(
            available == {'skill', 'web_fetch', *(f'edi-{name}' for name in names)}
            for names in catalogues
        ), 'Copilot must keep shell, file, agent and unrelated MCP tools out of the allowlist'
    capabilities = [row['capabilities'] for row in rows if row['event'] == 'acp-client']
    assert capabilities and all(
        not capability.get('fs') and not capability.get('terminal') for capability in capabilities
    ), 'ACP must not offer file access or a terminal to Copilot'
    opens = [row for row in rows if row['event'] == 'copilot-session-open']
    bridges = [row for row in rows if row['event'] == 'mcp-tools']
    sessions = [row['session'] for row in opens]
    assert len(set(sessions)) == len(sessions) >= 2, (
        'Copilot must open a distinct conversation session after its initial account probe'
    )
    assert [row['session'] for row in bridges] == sessions and len({
        row['bridge_pid'] for row in bridges
    }) == len(sessions), 'Every Copilot session must initialize exactly one edi tool-server bridge'
    for opened in opens:
        assert not opened['inherited_skills'], (
            'Copilot project discovery must not load a second copy of any bundled skill'
        )
    (prompt,) = [row for row in rows if row['event'] == 'prompt']
    assert prompt['session'] in sessions[1:], (
        'The user prompt must use its own ACP session and edi tool connection'
    )
    commands = [
        row['text']
        for row in rows[: rows.index(prompt)]
        if row['event'] == 'account-command' and row['session'] == prompt['session']
    ]
    assert commands == ['/user switch selected-user', '/user show'], (
        'Copilot must switch to and read back the selected login in the conversation session'
    )
    (identity,) = [
        row
        for row in rows[: rows.index(prompt)]
        if row['event'] == 'copilot-identity' and row['session'] == prompt['session']
    ]
    assert (
        identity['login'] == prompt['identity'] == 'selected-user'
        and identity['host'] == 'github.com'
    ), 'The selected login and host must be confirmed in the same session before user input'
    assert [row['session'] for row in rows if row['event'] == 'mcp-reply'] == [
        prompt['session']
    ], 'The user conversation must execute the selected-file read through its own bridge'
    require_selected_file_reply(rows)
    check_skill_copies(turns, 'copilot', set(catalogues[0]))


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
@pytest.mark.parametrize('provider', ['claude', 'copilot'])
def test_runtime_instructions_name_only_tools_the_provider_has(tmp_path, provider):
    rows, turns, catalogues = probe_tool_catalogue(tmp_path, provider)
    (prompt,) = [row for row in rows if row['event'] == 'prompt']
    if provider == 'claude':
        instructions = [
            turn['instructions'] for turn in turns if prompt['session'] in turn['argv']
        ]
    else:
        instructions = [
            row['instructions']
            for row in rows[: rows.index(prompt)]
            if row['event'] == 'copilot-session-open' and row['session'] == prompt['session']
        ]
    assert instructions, 'The runtime must receive instructions before the user prompt'
    for text in instructions:
        check_instructions(text, provider, set(catalogues[0]))


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
def test_copilot_recognizes_tool_and_skill_titles_without_an_acp_name(tmp_path):
    rows, _ = run_probe(tmp_path, 'copilot', scenario='copilot-tool-titles')
    require_selected_file_reply(rows)
    log = (tmp_path / 'desktop.log').read_text(encoding='utf-8')
    assert all(
        f'title {title} fields' in log
        for title in ('Using skill: project-assistance', 'edi-read_selected_file')
    ), 'Both title-only ACP calls must reach tool classification during the turn'
    assert 'a tool call names no tool' not in log, (
        'The classifier must recognize both the edi tool and the skill loader by title'
    )


def require_selected_file_reply(rows):
    replies = [row['result'] for row in rows if row['event'] == 'mcp-reply']
    assert len(replies) == 1 and not replies[0].get('isError'), (
        'The dispatcher must return a successful MCP reply for the attached-file read'
    )
    assert any(
        json.loads(item['text']).get('selected_text', {}).get('text') == 'visible'
        for item in replies[0]['content']
    ), 'The MCP reply must carry exactly the selected bytes from the attached sample'


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
@pytest.mark.parametrize('scenario', ['wrong-login', 'wrong-host'])
def test_copilot_refuses_input_for_a_different_account(tmp_path, scenario):
    rows, _ = run_probe(tmp_path, 'copilot', scenario=scenario)
    (identity,) = [row for row in rows if row['event'] == 'copilot-identity']
    assert (identity['login'], identity['host']) == (
        ('different-user', 'github.com')
        if scenario == 'wrong-login'
        else ('selected-user', 'other.ghe.com')
    ), 'The turn runtime must report the mismatched login or host'
    assert not any(row['event'] in {'prompt', 'mcp-reply'} for row in rows), (
        'An account that fails the live proof must receive no prompt or tool call'
    )


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
def test_copilot_denies_permission_and_stops_an_unlisted_tool(tmp_path):
    rows, _ = run_probe(tmp_path, 'copilot', scenario='foreign-tool')
    (permission,) = [row for row in rows if row['event'] == 'copilot-permission']
    assert permission['outcome'] == {'outcome': 'selected', 'optionId': 'no'}, (
        'Copilot must receive the reject-once answer to an unlisted tool permission request'
    )
    assert [
        row['event']
        for row in rows
        if row['event'] in {'prompt', 'copilot-permission', 'copilot-foreign-tool', 'mcp-reply'}
    ] == ['prompt', 'copilot-permission', 'copilot-foreign-tool'], (
        'The runtime must attempt the unlisted tool without calling the edi MCP dispatcher'
    )


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
def test_claude_identity_mismatch_refuses_before_a_prompt(tmp_path):
    rows, _ = run_probe(tmp_path, 'claude', mismatch=True)
    assert [row['identity'] for row in rows if row['event'] == 'claude-readback'] == [
        'different@example.invalid'
    ], 'The mismatched principal must come from the turn runtime, after the home check succeeds'
    assert not any(row['event'] == 'prompt' for row in rows), (
        'A Claude login for a different account must be refused before any user prompt reaches it'
    )
