# SPDX-License-Identifier: BSD-3-Clause
"""Local stream-json and ACP peers. The configured MCP server does the tool work."""

import json
import os
import re
import select
import subprocess
import sys
import threading
import time
from contextlib import ExitStack, contextmanager
from pathlib import Path

MCP_VERSION = '2025-11-25'
TOOL = 'read_selected_file'
COPILOT_MODELS = [
    {
        'id': 'model',
        'name': 'Model',
        'category': 'model',
        'type': 'select',
        'currentValue': 'gpt-4.1',
        'options': [{'value': 'gpt-4.1', 'name': 'GPT-4.1'}],
    }
]
# copilot-question-composer: a third question; the composer cannot answer while the card
# waits.
# copilot-question-exit-before-receipt: the CLI reads edi's answer from the bridge and exits
# before it reports the call completed.
# copilot-question-late-output: after the read, buffered text and thinking, and a completion of
# another call of the same tool, then the exit, still without this call's completion.
# copilot-question-receipt-then-exit: the CLI reports this call completed and exits at once.
QUESTION_SCENARIOS = {
    'copilot-question-no-text',
    'copilot-question-composer',
    'copilot-question-exit-before-receipt',
    'copilot-question-late-output',
    'copilot-question-receipt-then-exit',
}
SAMPLE_QUESTION = {'header': 'Sample', 'id': 'sample', 'options': [{'label': 'Powder'}]}
# copilot-settings-*: a second model that takes a reasoning effort, as the pinned CLI lists one.
EFFORT_MODEL = 'fixture-effort'
EFFORT_LEVELS = ['low', 'medium', 'high']


def copilot_options(state):
    # The configuration options as ACP reports them for this process's current selection.
    scenario = os.environ.get('EDI_PROVIDER_TEST_SCENARIO', '')
    if scenario in {'copilot-listed-default', 'copilot-model-refresh'} or (
        scenario == 'copilot-late-default' and state.get('catalogue_refreshed')
    ):
        effort_model = {'value': 'gpt-6.2-sol', 'name': 'GPT-6.2 Sol'}
    elif scenario.startswith('copilot-settings-'):
        effort_model = {'value': EFFORT_MODEL, 'name': 'Fixture Effort'}
    else:
        return COPILOT_MODELS
    model = {
        **COPILOT_MODELS[0],
        'currentValue': state['model'],
        'options': [*COPILOT_MODELS[0]['options'], effort_model],
    }
    if state['model'] != effort_model['value']:
        return [model]
    effort = {
        'id': 'thought_level',
        'name': 'Reasoning effort',
        'category': 'thought_level',
        'type': 'select',
        'currentValue': state['effort'],
        'options': [{'value': level, 'name': level} for level in EFFORT_LEVELS],
    }
    return [model, effort]


def copilot_set_option(request, state, scenario):
    # copilot-settings-delayed: the CLI applies a setting a moment after it is asked, and a prompt
    # sent before its answer would run with the old one. -kept: it keeps the old values.
    # -no-options: its answer carries no configuration options.
    params = request['params']
    observe('copilot-set-option', config=params['configId'], value=params['value'])
    if scenario == 'copilot-settings-delayed':
        ready, _, _ = select.select([sys.stdin], [], [], 0.3)
        if ready:
            raise ValueError('A message arrived before the CLI applied the settings')
    if scenario == 'copilot-settings-no-options':
        return {}
    if scenario != 'copilot-settings-kept':
        state['model' if params['configId'] == 'model' else 'effort'] = params['value']
    return {'configOptions': copilot_options(state)}


CREDENTIALS = {
    'ANTHROPIC_API_KEY',
    'ANTHROPIC_AUTH_TOKEN',
    'ANTHROPIC_BASE_URL',
    'ANTHROPIC_PROFILE',
    'CLAUDE_CODE_OAUTH_TOKEN',
    'CLAUDE_CODE_USE_BEDROCK',
    'CLAUDE_CODE_USE_VERTEX',
    'CLAUDE_CODE_USE_FOUNDRY',
    'CLAUDECODE',
    'COPILOT_GITHUB_TOKEN',
    'COPILOT_GH_HOST',
    'COPILOT_ALLOW_ALL',
    'COPILOT_MODEL',
    'COPILOT_PROVIDER_API_KEY',
    'COPILOT_PROVIDERS_CONFIG',
    'GH_TOKEN',
    'GITHUB_TOKEN',
    'GH_HOST',
}
CLAUDE_KEY = 'ANTHROPIC_API_KEY'
KEY_SENTINEL = 'fixture-api-key-never-displayed'


def observe(event, **fields):
    with Path(os.environ['EDI_PROVIDER_TEST_RECEIPT']).open('a', encoding='utf-8') as receipt:
        receipt.write(json.dumps({'event': event, **fields}) + '\n')


def write(message, stream=sys.stdout):
    print(json.dumps(message), file=stream, flush=True)


def response(request, result):
    return {'jsonrpc': '2.0', 'id': request['id'], 'result': result}


@contextmanager
def mcp_connection(server, session=None):
    # MCP 2025-11-25 lifecycle, stdio transport and tools examples.
    executable = Path(server['command']).resolve()
    if executable != Path(os.environ['EDI_PROVIDER_TEST_GUARD']).resolve():
        raise ValueError('The fixture only starts the MCP guard from the test build')
    if server.get('args') != ['mcp']:
        raise ValueError('The configured guard must run in MCP mode')
    with subprocess.Popen(
        [str(executable), *server.get('args', [])],
        env={**os.environ, **server.get('env', {})},
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        text=True,
        encoding='utf-8',
    ) as process:

        def request(method, params, request_id):
            write(
                {'jsonrpc': '2.0', 'id': request_id, 'method': method, 'params': params},
                process.stdin,
            )
            result = json.loads(process.stdout.readline())
            if result.get('id') != request_id or result.get('jsonrpc') != '2.0':
                raise ValueError(f'MCP response does not match request {request_id}')
            return result['result']

        request.process = process  # a scenario may end the bridge itself
        try:
            ready = request(
                'initialize',
                {
                    'protocolVersion': MCP_VERSION,
                    'capabilities': {},
                    'clientInfo': {'name': 'offline-test', 'version': '1.0'},
                },
                1,
            )
            if 'tools' not in ready['capabilities']:
                raise ValueError('The MCP server did not advertise tools')
            write({'jsonrpc': '2.0', 'method': 'notifications/initialized'}, process.stdin)
            tools = request('tools/list', {}, 2)['tools']
            names = sorted(tool['name'] for tool in tools)
            observe('mcp-tools', names=names, session=session, bridge_pid=process.pid)
            yield names, request
        finally:
            process.stdin.close()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()


def tool_arguments(prompt):
    return {
        'file_id': prompt.split('fixture-file-id=', 1)[1].split()[0],
        'offset': 2,
        'max_bytes': 7,
        'purpose': 'Read the attached sample',
    }


def call_tool(request, prompt, session=None):
    reply = request('tools/call', {'name': TOOL, 'arguments': tool_arguments(prompt)}, 3)
    observe('mcp-reply', result=reply, session=session)
    return '\n'.join(entry['text'] for entry in reply['content'] if entry['type'] == 'text')


def replay_tool_calls(session, prompt, request):
    replay_path = os.environ.get('EDI_PROVIDER_TEST_REPLAY')
    if not replay_path:
        return None
    replay = json.loads(Path(replay_path).read_text(encoding='utf-8'))
    if replay['prompt'] not in prompt:
        raise ValueError('The desktop did not send the recorded user turn')
    for index, call in enumerate(replay['calls'], start=10):
        observe('replay-request', session=session, request=call)
        reply = request('tools/call', call, index)
        observe('replay-reply', session=session, result=reply)
    return replay['final_text']


def reply_for_turn(session, prompt, request, scenario, *, claude_turn=False):
    replay = replay_tool_calls(session, prompt, request)
    if replay is not None:
        return replay
    if scenario == 'claude-question-cancelled':
        return 'visible reply after the cancelled question'
    return call_tool(request, prompt, None if claude_turn else session)


def option(argv, key):
    return argv[argv.index(key) + 1]


def mcp_config(argv, flag):
    value = option(argv, flag).removeprefix('@')
    raw = value if value.lstrip().startswith('{') else Path(value).read_text(encoding='utf-8')
    servers = json.loads(raw)['mcpServers']
    observe('mcp-config', names=sorted(servers))
    return servers['edi']


def claude_tool_turn(session, name, call_id, result, *, is_error=False):
    write({
        'type': 'assistant',
        'session_id': session,
        'parent_tool_use_id': None,
        'message': {
            'id': f'msg_{call_id}',
            'type': 'message',
            'role': 'assistant',
            'model': 'sonnet',
            'content': [
                {
                    'type': 'tool_use',
                    'id': call_id,
                    'name': name,
                    'input': {'purpose': 'Fixture call'},
                }
            ],
            'stop_reason': 'tool_use',
            'stop_sequence': None,
            'usage': {'input_tokens': 16, 'output_tokens': 8},
        },
    })
    reply = {'type': 'tool_result', 'tool_use_id': call_id, 'content': result}
    if is_error:
        reply['is_error'] = True
    write({
        'type': 'user',
        'session_id': session,
        'parent_tool_use_id': None,
        'message': {'role': 'user', 'content': [reply]},
    })


def claude_misnamed_calls(session):
    # As the pinned CLI streams it: edi's tool called three times, then once without the
    # server prefix, which the CLI itself refuses, then once more by its full name.
    for index in range(3):
        claude_tool_turn(
            session,
            f'mcp__edi__{TOOL}',
            f'toolu_fixture_{index}',
            [{'type': 'text', 'text': '{}'}],
        )
    claude_tool_turn(
        session,
        TOOL,
        'toolu_fixture_bare',
        f'<tool_use_error>Error: No such tool available: {TOOL}</tool_use_error>',
        is_error=True,
    )
    claude_tool_turn(
        session, f'mcp__edi__{TOOL}', 'toolu_fixture_after', [{'type': 'text', 'text': '{}'}]
    )
    observe('claude-misnamed-tool', session=session)


def copilot_misnamed_calls(session):
    # edi's tool called three times by the CLI's `edi-<tool>` name, then once without the
    # prefix, which the closed tool list refuses.
    for index in range(3):
        call = {
            'toolCallId': f'fixture-call-{index}',
            'title': f'edi-{TOOL}',
            'name': f'edi-{TOOL}',
            'kind': 'other',
        }
        acp_update(session, sessionUpdate='tool_call', status='pending', **call)
        acp_update(
            session,
            sessionUpdate='tool_call_update',
            status='completed',
            rawInput={'purpose': 'Fixture'},
            **call,
        )
    acp_update(
        session,
        sessionUpdate='tool_call',
        toolCallId='fixture-call-bare',
        title=TOOL,
        name=TOOL,
        kind='other',
        status='failed',
    )
    observe('copilot-misnamed-tool', session=session)


def copilot_unnamed_call(session):
    # The pinned CLI's turn start: its notice from the closed tool list as a message, then a
    # running tool call that carries only its id (ACP's name is optional), completed later.
    acp_update(
        session,
        sessionUpdate='agent_message_chunk',
        messageId='fixture-notice',
        content={'type': 'text', 'text': 'Info: Disabled tools: bash, glob, view'},
    )
    call = {'toolCallId': 'call_fixtureUnnamed01', 'title': '', 'kind': 'other'}
    acp_update(session, sessionUpdate='tool_call', status='in_progress', **call)
    acp_update(
        session,
        sessionUpdate='tool_call_update',
        status='completed',
        rawInput={'purpose': 'x'},
        **call,
    )
    observe('copilot-unnamed-tool', session=session)


def copilot_title_calls(session, prompt):
    # CLI 1.0.116 sends these titles without a name or _meta.
    for call in (
        {'toolCallId': 'fixture-skill-title', 'title': 'Using skill: project-assistance'},
        {'toolCallId': 'fixture-tool-title', 'title': f'edi-{TOOL}'},
    ):
        acp_update(session, sessionUpdate='tool_call', status='in_progress', kind='other', **call)
        acp_update(
            session,
            sessionUpdate='tool_call_update',
            toolCallId=call['toolCallId'],
            status='completed',
            rawInput=tool_arguments(prompt) if call['toolCallId'] == 'fixture-tool-title' else {},
        )


def copilot_fixture_host(scenario):
    return {
        'wrong-host': 'other.ghe.com',
        'copilot-work-send': 'work.ghe.com',
    }.get(scenario, 'github.com')


def copilot_headless(identity, argv):
    # The CLI's server mode as edi uses it: framed auth.getStatus, account.getQuota and models.list
    # requests.
    scenario = os.environ.get('EDI_PROVIDER_TEST_SCENARIO', '')
    while True:
        header = b''
        while not header.endswith(b'\r\n\r\n'):
            byte = sys.stdin.buffer.read(1)
            if not byte:
                return
            header += byte
        length = int(header.split(b':', 1)[1].strip())
        request = json.loads(sys.stdin.buffer.read(length))
        if request.get('method') == 'auth.getStatus':
            # The pinned CLI's shape: the active login and its host, read from the account's home.
            login = 'different-user' if scenario == 'wrong-login' else identity
            host = f'https://{copilot_fixture_host(scenario)}'
            observe('copilot-auth-status', login=login, host=host)
            result = {
                'isAuthenticated': True,
                'authType': 'user',
                'host': host,
                'login': login,
                'statusMessage': f'Logged in as {login}',
            }
        elif request.get('method') == 'account.getQuota':
            observe('copilot-quota-read')
            snapshot = {
                'isUnlimitedEntitlement': False,
                'entitlementRequests': 300,
                'usedRequests': 144,
                'usageAllowedWithExhaustedQuota': True,
                'remainingPercentage': 52.0,
                'overage': 0,
                'overageAllowedWithExhaustedQuota': True,
                'resetDate': '2026-12-01T00:00:00.000Z',
            }
            result = {'quotaSnapshots': {'premium_interactions': snapshot}}
        elif request.get('method') == 'models.list':
            # The pinned CLI's shape: a model without effort levels has neither field.
            observe('copilot-models-read')
            models = [{'id': 'gpt-4.1', 'name': 'GPT-4.1', 'capabilities': {}}]
            if scenario in {
                'copilot-listed-default',
                'copilot-model-refresh',
                'copilot-late-default',
            }:
                models.append({
                    'id': 'gpt-6.2-sol',
                    'name': 'GPT-6.2 Sol',
                    'capabilities': {},
                    'supportedReasoningEfforts': ['medium', 'high'],
                    'defaultReasoningEffort': 'medium',
                })
            if scenario.startswith('copilot-settings-'):
                # copilot-settings-no-default: the list names the efforts but no default.
                models.append({
                    'id': EFFORT_MODEL,
                    'name': 'Fixture Effort',
                    'capabilities': {},
                    'supportedReasoningEfforts': EFFORT_LEVELS,
                    **(
                        {}
                        if scenario == 'copilot-settings-no-default'
                        else {'defaultReasoningEffort': 'medium'}
                    ),
                })
            result = {'models': [] if scenario == 'copilot-partial-catalogue' else models}
        elif request.get('method') == 'session.create' and scenario == 'copilot-headless-trial':
            observe('copilot-headless-session-create', params=request.get('params', {}))
            session = f'{identity}-headless'
            if '--additional-mcp-config' in argv:
                with mcp_connection(mcp_config(argv, '--additional-mcp-config'), session):
                    pass
            result = {'sessionId': session}
        else:
            raise ValueError('The fixture received an unexpected Copilot headless method')
        body = json.dumps(response(request, result)).encode()
        sys.stdout.buffer.write(b'Content-Length: %d\r\n\r\n' % len(body) + body)
        sys.stdout.buffer.flush()


def claude_hook(session):
    # A hook from settings edi cannot see (an organisation's server-managed settings), as the
    # stream reports it.
    write({
        'type': 'system',
        'subtype': 'hook_started',
        'hook_name': 'SessionStart:startup',
        'session_id': session,
    })
    observe('claude-hook', session=session)


def claude_question_bridge_lost(request):
    # A question card, then the bridge to edi's tools ends while it is open, so edi cannot write
    # the answer; the turn goes on a while longer so the card stays open to be answered.
    threading.Timer(0.5, request.process.kill).start()
    try:
        request(
            'tools/call',
            {
                'name': 'request_user_input',
                'arguments': {
                    'questions': [
                        {
                            'header': 'Probe',
                            'id': 'radiation_probe',
                            'question': 'Which probe was used?',
                            'options': [{'label': 'Neutron'}, {'label': 'X-ray'}],
                        }
                    ]
                },
            },
            5,
        )
    except (ValueError, OSError):
        observe('claude-question-bridge-lost')
    time.sleep(4)


# What a scenario does while the first message is answered: a hook runs, or the bridge ends.
CLAUDE_DURING_MESSAGE = {
    'claude-late-hook': lambda session, _request: claude_hook(session),
    'claude-question-write-fails': lambda _session, request: claude_question_bridge_lost(request),
    'claude-question-cancelled': lambda _session, request: claude_question_cancelled(request),
}


def claude_question_cancelled(request):
    # A question card the runtime cancels (MCP notifications/cancelled) half a second later; the
    # turn then goes on without its answer.
    question = {
        'questions': [
            {
                'header': 'Probe',
                'id': 'radiation_probe',
                'question': 'Which probe was used?',
                'options': [{'label': 'Neutron'}, {'label': 'X-ray'}],
            }
        ]
    }
    asking = threading.Thread(
        target=lambda: request(
            'tools/call', {'name': 'request_user_input', 'arguments': question}, 6
        ),
        daemon=True,
    )
    asking.start()
    time.sleep(0.5)
    write(
        {'jsonrpc': '2.0', 'method': 'notifications/cancelled', 'params': {'requestId': 6}},
        request.process.stdin,
    )
    observe('claude-question-cancelled')
    time.sleep(1.5)


def claude_later_process():
    # Whether an earlier process already started in this account's home.
    marker = Path(os.environ['CLAUDE_CONFIG_DIR'], 'fixture-processes')
    later = marker.exists()
    marker.write_text('started', encoding='utf-8')
    return later


def claude(argv, identity, skills, tools, request):
    # Offline readback from the pinned Claude CLI: both controls precede the first user message.
    session = option(argv, '--resume' if '--resume' in argv else '--session-id')
    qualified_tools = [f'mcp__edi__{name}' for name in tools]
    init_sent = False
    scenario = os.environ.get('EDI_PROVIDER_TEST_SCENARIO', '')
    pending = scenario == 'pending-mcp'
    # claude-thread-hook: every process after the first in this home (the start's) runs a hook
    # as it starts; claude-late-hook: one runs while the first message is answered.
    hook_at_start = claude_later_process() and scenario == 'claude-thread-hook'
    hooked = False
    for line in sys.stdin:
        message = json.loads(line)
        if message['type'] == 'control_request':
            subtype = message['request']['subtype']
            if subtype == 'initialize':
                reply = {
                    'commands': [
                        {
                            'name': f'edi:{skill}',
                            'description': 'Bundled skill',
                            'argumentHint': '',
                        }
                        for skill in skills
                    ],
                    'models': [{'value': 'sonnet', 'displayName': 'Sonnet', 'description': ''}],
                    'account': {'email': identity, 'subscriptionType': 'pro'},
                }
                observe('claude-readback', identity=identity, session=session)
                if hook_at_start and not hooked:
                    hooked = True
                    claude_hook(session)
            elif subtype == 'mcp_status':
                status = 'pending' if pending else 'connected'
                server = {'name': 'edi', 'status': status, 'transport': 'stdio'}
                if not pending:
                    server['tools'] = [{'name': name, 'annotations': {}} for name in tools]
                observe('claude-mcp-status', status=status, session=session)
                pending = False
                reply = {'mcpServers': [server]}
            elif subtype == 'get_context_usage':
                reply = {
                    'categories': [
                        {'id': 'system_prompt', 'name': 'System prompt', 'kind': 'used'},
                        {'id': 'mcp_tools', 'name': 'MCP tools', 'kind': 'used'},
                        {'id': 'skills', 'name': 'Skills', 'kind': 'used'},
                    ],
                    'mcpTools': [
                        {'name': name, 'serverName': 'edi', 'tokens': 35, 'isLoaded': False}
                        for name in qualified_tools
                    ],
                }
            else:
                reply = {}
            observe('claude-control', subtype=subtype, session=session)
            write({
                'type': 'control_response',
                'response': {
                    'subtype': 'success',
                    'request_id': message['request_id'],
                    'response': reply,
                },
            })
            continue
        if message['type'] != 'user':
            continue
        content = message['message']['content']
        prompt = (
            content
            if isinstance(content, str)
            else ' '.join(part['text'] for part in content if part['type'] == 'text')
        )
        observe('prompt', identity=identity, text=prompt, session=session)
        if not init_sent:
            init_sent = True
            observe('claude-init', session=session)
            write({
                'type': 'system',
                'subtype': 'init',
                'session_id': session,
                'tools': [*option(argv, '--tools').split(','), *qualified_tools],
                'mcp_servers': [{'name': 'edi', 'status': 'connected'}],
                'plugins': [{'name': 'edi', 'path': option(argv, '--plugin-dir')}],
                'skills': [f'edi:{skill}' for skill in skills],
                'apiKeySource': 'user' if CLAUDE_KEY in os.environ else 'none',
                'model': 'sonnet',
                'cwd': str(Path.cwd()),
            })
        if not hooked and scenario in CLAUDE_DURING_MESSAGE:
            hooked = True
            CLAUDE_DURING_MESSAGE[scenario](session, request)
        leaf = reply_for_turn(session, prompt, request, scenario, claude_turn=True)
        if os.environ.get('EDI_PROVIDER_TEST_SCENARIO') == 'misnamed-tool':
            claude_misnamed_calls(session)
        write({
            'type': 'assistant',
            'session_id': session,
            'parent_tool_use_id': None,
            'message': {
                'id': 'msg_offline_fixture',
                'type': 'message',
                'role': 'assistant',
                'model': 'sonnet',
                'content': [{'type': 'text', 'text': leaf}],
                'stop_reason': 'end_turn',
                'stop_sequence': None,
                'usage': {'input_tokens': 16, 'output_tokens': 8},
            },
        })
        write({
            'type': 'result',
            'subtype': 'success',
            'is_error': False,
            'result': leaf,
            'session_id': session,
            'num_turns': 1,
        })


def acp_update(session, **update):
    write({
        'jsonrpc': '2.0',
        'method': 'session/update',
        'params': {'sessionId': session, 'update': update},
    })


def copilot_question(session, mcp_request, arguments, *, ending='receipt'):
    # edi's question call as the CLI reports it: running, then completed once it has read edi's
    # result (ending 'receipt'); the other endings exit after the read, as the scenarios describe.
    call = {'toolCallId': 'fixture-question', 'title': 'edi-request_user_input', 'kind': 'other'}
    acp_update(
        session, sessionUpdate='tool_call', status='in_progress', rawInput=arguments, **call
    )
    reply = mcp_request('tools/call', {'name': 'request_user_input', 'arguments': arguments}, 4)
    if ending == 'receipt':
        acp_update(session, sessionUpdate='tool_call_update', status='completed', **call)
        return reply
    observe('copilot-question-answered', result=reply, session=session)
    if ending == 'late-output':
        acp_update(
            session,
            sessionUpdate='agent_thought_chunk',
            content={'type': 'text', 'text': 'Thinking buffered before the read.'},
        )
        acp_update(
            session,
            sessionUpdate='agent_message_chunk',
            content={'type': 'text', 'text': 'Text buffered before the read.'},
        )
        other = {**call, 'toolCallId': 'fixture-question-other'}
        acp_update(session, sessionUpdate='tool_call_update', status='completed', **other)
    if ending == 'receipt-then-exit':
        acp_update(session, sessionUpdate='tool_call_update', status='completed', **call)
    sys.stdout.flush()
    os._exit(0)


def publish_copilot_model_refresh(session, scenario, state):
    if scenario in {'copilot-model-refresh', 'copilot-late-default'} and not state.get(
        'catalogue_refreshed'
    ):
        state['catalogue_refreshed'] = True
        fresh = copilot_options(state)
        if scenario == 'copilot-model-refresh':
            fresh[0]['options'].append({
                'value': 'fixture-added-model',
                'name': 'New catalogue model',
            })
        observe('copilot-catalogue-refresh', session=session)
        acp_update(session, sessionUpdate='config_option_update', configOptions=fresh)


def copilot_prompt(session, identity, mcp_request, prompt, scenario, state):
    if not prompt.startswith('/'):
        observe('copilot-prompt-settings', model=state['model'], effort=state['effort'])
    if prompt.startswith('/user switch ') or prompt == '/user show':
        observe('account-command', text=prompt, session=session)
        if prompt == '/user show':
            login = 'different-user' if scenario == 'wrong-login' else identity
            host = copilot_fixture_host(scenario)
            observe('copilot-identity', login=login, host=host, session=session)
            acp_update(
                session,
                sessionUpdate='agent_message_chunk',
                content={'type': 'text', 'text': f'Signed in as @{login} on {host}'},
            )
        return
    observe('prompt', identity=identity, text=prompt, session=session)
    if mcp_request is None:
        raise ValueError('ACP prompt arrived before MCP discovery')
    publish_copilot_model_refresh(session, scenario, state)
    if scenario == 'foreign-tool':
        call = {
            'toolCallId': 'fixture-foreign-call',
            'title': 'Unlisted fixture tool',
            'name': 'fixture_unlisted_tool',
            'kind': 'other',
            'status': 'pending',
        }
        write({
            'jsonrpc': '2.0',
            'id': 'fixture-permission',
            'method': 'session/request_permission',
            'params': {
                'sessionId': session,
                'toolCall': call,
                'options': [
                    {'optionId': 'yes', 'name': 'Allow once', 'kind': 'allow_once'},
                    {'optionId': 'no', 'name': 'Reject once', 'kind': 'reject_once'},
                ],
            },
        })
        answer = json.loads(sys.stdin.readline())
        if answer.get('id') != 'fixture-permission':
            raise ValueError('ACP must correlate the tool permission answer')
        observe('copilot-permission', outcome=answer.get('result', {}).get('outcome'))
        observe('copilot-foreign-tool', session=session)
        acp_update(session, sessionUpdate='tool_call', **{**call, 'status': 'in_progress'})
        return
    if scenario == 'misnamed-tool':
        copilot_misnamed_calls(session)
    if scenario == 'copilot-unnamed-tool':
        copilot_unnamed_call(session)
    if scenario == 'copilot-tool-titles':
        copilot_title_calls(session, prompt)
    if scenario == 'copilot-question-at-limit':
        # A shared text exactly at the card's 4096-byte limit, beside headed questions.
        copilot_question(
            session,
            mcp_request,
            {
                'question': 'Q' * 4096,
                'questions': [
                    {'header': 'Probe', 'id': 'probe', 'options': [{'label': 'Neutron'}]},
                    {'header': 'Sample', 'id': 'sample', 'options': [{'label': 'Powder'}]},
                ],
            },
        )
        observe('copilot-question-at-limit-answered', session=session)
    # As Copilot 1.0.116 with MAI Code 2 sent it: one shared text, none per question.
    if scenario in QUESTION_SCENARIOS:
        reply = copilot_question(
            session,
            mcp_request,
            {
                'question': 'Which probe and wavelength were used?',
                'questions': [
                    {
                        'header': 'Probe',
                        'id': 'radiation_probe',
                        'options': [{'label': 'Neutron'}, {'label': 'X-ray'}],
                    },
                    {
                        'header': 'Wavelength',
                        'id': 'wavelength',
                        'options': [{'label': '1.494 Å'}, {'label': '1.886 Å'}],
                    },
                    *([SAMPLE_QUESTION] if scenario == 'copilot-question-composer' else []),
                ],
            },
            ending={
                'copilot-question-exit-before-receipt': 'exit',
                'copilot-question-late-output': 'late-output',
                'copilot-question-receipt-then-exit': 'receipt-then-exit',
            }.get(scenario, 'receipt'),
        )
        observe('copilot-question-answered', result=reply, session=session)
    if scenario == 'copilot-late-name':
        # A call first titled as one of edi's tools, whose later update names an unlisted tool.
        call = {'toolCallId': 'fixture-late-name', 'kind': 'other'}
        acp_update(
            session, sessionUpdate='tool_call', status='pending', title=f'edi-{TOOL}', **call
        )
        acp_update(
            session,
            sessionUpdate='tool_call_update',
            status='in_progress',
            name='fixture_unlisted_tool',
            **call,
        )
        observe('copilot-late-name', session=session)
        # The runtime goes on as if nothing stopped it: this reply must never reach the transcript.
        acp_update(
            session,
            sessionUpdate='agent_message_chunk',
            content={'type': 'text', 'text': 'visible continuation after the unlisted tool'},
        )
        return
    acp_update(
        session,
        sessionUpdate='agent_message_chunk',
        content={'type': 'text', 'text': reply_for_turn(session, prompt, mcp_request, scenario)},
    )


def copilot_check_skills(params, skills):
    # The CLI reads project skills from its working folder: only the copy that names edi's tools
    # as Copilot calls them may be there to read (edi-feedback 139).
    cwd = Path(params.get('cwd', '/nonexistent'))
    # The CLI reads them from every folder above it too.
    if any((folder / '.agents' / 'skills').exists() for folder in [cwd, *cwd.parents][:4]):
        raise ValueError('The working folder sees skills written for another runtime')
    for name, text in skills.items():
        if re.search(r'(?<![\w-])request_user_input(?![\w-])', text):
            raise ValueError(f'The skill {name} names a question tool Copilot does not have')


# The CLI names its log after its own start time in milliseconds and its pid.
LOG_NAME = f'process-{int(time.time() * 1000)}-{os.getpid()}.log'


def copilot_log(argv, line, name=LOG_NAME):
    # A line of the CLI's own process log, in its shape, when edi asked for one.
    if '--log-dir' not in argv:
        return
    log_dir = Path(option(argv, '--log-dir'))
    log_dir.mkdir(parents=True, exist_ok=True)
    with (log_dir / name).open('a', encoding='utf-8') as log:
        log.write(f'2026-11-29T08:00:00.000Z {line}\n')


def copilot_initialize(argv, identity, params, scenario):
    observe('acp-client', capabilities=params.get('clientCapabilities', {}))
    # The pinned CLI names the account it signed in with as it fetches that account's managed
    # settings. copilot-other-process-account: this process chose another login than the one the
    # auth status reports; copilot-no-process-account: it names none; copilot-stale-log: it names
    # none, while an earlier process's log beside it names the right one;
    # copilot-delayed-process-account: it names it 1.5 seconds later; copilot-retiring-log: it
    # names none, while the launch it replaces writes a matching log after it started.
    login = 'different-user' if scenario == 'copilot-other-process-account' else identity
    host = 'github.com' if scenario == 'wrong-host' else copilot_fixture_host(scenario)
    line = (
        '[INFO] [rust:native_managed_settings::implementation] [managedSettings] '
        f'self-fetch starting for account https://{host}/{login}'
    )
    if scenario == 'copilot-stale-log':
        earlier = int(time.time() * 1000) - 3_600_000
        copilot_log(argv, line, name=f'process-{earlier}-1.log')
    elif scenario == 'copilot-retiring-log' and '--log-dir' in argv:
        # The launch being replaced, still running, writes a log naming the right account just
        # after this one started: beside this launch's log and in its own folder.
        now = int(time.time() * 1000)
        retiring = f'process-{now}-{os.getpid() + 1}.log'
        copilot_log(argv, line, name=retiring)
        earlier = Path(option(argv, '--log-dir')).parent / 'retiring-launch'
        copilot_log(['--log-dir', str(earlier)], line, name=retiring)
    elif scenario == 'copilot-delayed-process-account':
        threading.Timer(1.5, copilot_log, args=(argv, line)).start()
    elif scenario != 'copilot-no-process-account':
        copilot_log(argv, line)
    return {
        'protocolVersion': 1,
        'agentCapabilities': {'loadSession': True},
        'agentInfo': {'name': 'copilot', 'version': '1.0'},
        'authMethods': [],
    }


def copilot(argv, identity, skills, resources):
    # ACP v1 initialize, session/new, session/prompt and agent_message_chunk.
    scenario = os.environ.get('EDI_PROVIDER_TEST_SCENARIO', '')
    sessions = {}
    bridges = {}
    state = {'model': COPILOT_MODELS[0]['currentValue'], 'effort': 'medium'}
    for line in iter(sys.stdin.readline, ''):
        request = json.loads(line)
        params = request.get('params', {})
        method = request.get('method')
        if method == 'initialize':
            result = copilot_initialize(argv, identity, params, scenario)
        elif method in {'session/new', 'session/load'}:
            if params.get('mcpServers'):
                raise ValueError('The same MCP server must not be installed twice')
            copilot_check_skills(params, skills)
            # The pinned CLI starts its own bridge to each configured MCP server for every session
            # it opens or loads, and keeps the earlier sessions' bridges running; a bridge edi does
            # not admit fails the MCP initialize handshake here, as it does in the CLI's log.
            first = not sessions
            session = params.get('sessionId') or f'{identity}-session-{len(sessions) + 1}'
            cwd = Path(params['cwd'])
            observe(
                'copilot-session-open',
                method=method,
                session=session,
                inherited_skills=[
                    path.parent.name
                    for folder in (cwd, *cwd.parents)
                    for path in (folder / '.agents/skills').glob('*/SKILL.md')
                ],
                instructions=read_instructions(cwd / 'AGENTS.md'),
            )
            bridges[session] = resources.enter_context(ExitStack())
            _, sessions[session] = bridges[session].enter_context(
                mcp_connection(mcp_config(argv, '--additional-mcp-config'), session)
            )
            observe('copilot-session-bridge', method=method, session=session)
            if first and scenario == 'copilot-mcp-blocked':
                # The CLI's warning when the account's Copilot policy blocks third-party
                # MCP servers (copilot help mcp), in its log line shape.
                copilot_log(
                    argv,
                    "[WARNING] Third-party MCP servers are disabled by your organization's "
                    'Copilot policy',
                )
            result = (
                {'sessionId': session, 'configOptions': copilot_options(state)}
                if method == 'session/new'
                else {'configOptions': copilot_options(state)}
            )
            write(response(request, result))
            acp_update(
                session,
                sessionUpdate='available_commands_update',
                availableCommands=[
                    # copilot-sign-in-no-user: a CLI that offers no account command over ACP.
                    *(
                        []
                        if scenario == 'copilot-sign-in-no-user'
                        else [{'name': 'user', 'description': 'Account actions'}]
                    ),
                    *({'name': skill, 'description': 'Bundled skill'} for skill in skills),
                ],
            )
            continue
        elif method == 'session/set_config_option':
            result = copilot_set_option(request, state, scenario)
        elif method == 'session/prompt':
            session = params['sessionId']
            if session not in sessions:
                raise ValueError('ACP prompt used an unopened account session')
            prompt = ' '.join(part['text'] for part in params['prompt'] if part['type'] == 'text')
            copilot_prompt(session, identity, sessions[session], prompt, scenario, state)
            if scenario == 'copilot-bridge-lost' and not prompt.startswith('/user'):
                # The session's bridge exits after a successful turn; the CLI starts no other.
                write(response(request, {'stopReason': 'end_turn'}))
                bridges.pop(session).close()
                observe('copilot-bridge-closed', session=session)
                continue
            result = {'stopReason': 'end_turn'}
        elif 'id' in request:
            write({
                'jsonrpc': '2.0',
                'id': request['id'],
                'error': {'code': -32601, 'message': 'Method not found'},
            })
            continue
        else:
            continue
        write(response(request, result))


def read_instructions(path):
    return path.read_text(encoding='utf-8') if path.is_file() else ''


def skill_bytes(root):
    return {
        path.relative_to(root).as_posix(): path.read_bytes().hex()
        for path in sorted(root.rglob('*'))
        if path.is_file()
    }


def workspace_for_launch(provider, argv, skill_root):
    if provider == 'claude' and '--plugin-dir' in argv:
        return skill_root.parents[2]
    if provider == 'copilot' and '--log-dir' in argv:
        # Each launch logs into <workspace>/.edi/copilot-logs/<launch>.
        log_dir = Path(option(argv, '--log-dir'))
        return next(folder.parent for folder in log_dir.parents if folder.name == '.edi')
    return None


def main():
    provider = sys.argv[1]
    argv = sys.argv[2:]
    home = os.environ['CLAUDE_CONFIG_DIR' if provider == 'claude' else 'COPILOT_HOME']
    account = Path(home) / 'fixture-account.txt'
    identity = account.read_text(encoding='utf-8').strip()
    skill_root = (
        Path(option(argv, '--plugin-dir')) / 'skills'
        if provider == 'claude' and '--plugin-dir' in argv
        else Path(os.environ.get('COPILOT_SKILLS_DIRS', '/nonexistent'))
    )
    skills = {
        skill.parent.name: skill.read_text(encoding='utf-8')
        for skill in sorted(skill_root.glob('*/SKILL.md'))
    }
    workspace = workspace_for_launch(provider, argv, skill_root)
    gh_config = os.environ.get('GH_CONFIG_DIR')
    prompt_flags = ('--system-prompt-file', '--append-system-prompt-file')
    prompt_files = {
        flag: read_instructions(Path(option(argv, flag))) for flag in prompt_flags if flag in argv
    }
    observe(
        'launch',
        argv=argv,
        home=home,
        credentials=sorted(CREDENTIALS.intersection(os.environ)),
        fixture_key_intact=os.environ.get(CLAUDE_KEY) == KEY_SENTINEL,
        updates_disabled=os.environ.get('DISABLE_UPDATES'),
        gh_config_empty=bool(
            gh_config and Path(gh_config).is_dir() and not any(Path(gh_config).iterdir())
        ),
        skill_files=skill_bytes(skill_root) if workspace else {},
        chatgpt_skill_files=skill_bytes(workspace / '.agents/skills') if workspace else {},
        prompt_files=prompt_files,
        instructions=next(iter(prompt_files.values()), ''),
    )
    if argv[:2] == ['auth', 'status']:
        write({
            'loggedIn': True,
            'authMethod': 'api-key' if CLAUDE_KEY in os.environ else 'claude.ai',
            'configDirectory': home,
        })
    elif argv[:2] == ['auth', 'login']:
        observe('claude-login-opened', pid=os.getpid())
        print('Opening browser: https://claude.ai/oauth/authorize', flush=True)
        print('Paste the sign-in code', flush=True)
        if sys.stdin.readline().strip() != 'offline-fixture-code':
            raise ValueError('The original Claude login must receive the fixture callback')
        observe('claude-login-completed', pid=os.getpid())
    elif provider == 'copilot' and '--headless' in argv:
        copilot_headless(identity, argv)
    elif argv[:1] == ['login']:
        # GitHub's device sign-in as the CLI prints it: the page and one-time code, then the login.
        if os.environ.get('EDI_PROVIDER_TEST_SCENARIO', '').startswith('copilot-sign-in'):
            observe('copilot-login-opened', pid=os.getpid())
            # copilot-sign-in-web: the CLI opens its browser sign-in itself and prints no page.
            if os.environ.get('EDI_PROVIDER_TEST_SCENARIO') != 'copilot-sign-in-web':
                page = 'https://github.com/login/device'
                print(f'To authenticate, visit {page} and enter code FIXT-0001', flush=True)
            print(f'Signed in successfully as {identity}.', flush=True)
        return
    else:
        with ExitStack() as resources:
            if provider == 'claude':
                names, request = resources.enter_context(
                    mcp_connection(mcp_config(argv, '--mcp-config'))
                )
                claude(argv, identity, skills, names, request)
            else:
                copilot(argv, identity, skills, resources)


if __name__ == '__main__':
    main()
