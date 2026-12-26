# SPDX-License-Identifier: BSD-3-Clause
"""An offline Copilot program whose turns a test ends, one by one, over a local connection.

The start is that of wire_peer.py. Then each prompt and each cancel edi writes goes to the test as
it is, and each line the test sends back is printed as the program's own; `exit` ends the program.
"""

import json
import os
import socket
import sys
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import wire_peer as peer


def print_answers(test):
    for line in test.makefile(encoding='utf-8'):
        if line.strip() == 'exit':
            os._exit(1)
        print(line, end='', flush=True)


def open_session(argv, request, skills, resources, number):
    session = f'session-{number}'
    server = peer.mcp_config(argv, '--additional-mcp-config')
    resources.enter_context(peer.mcp_connection(server, session))
    options = peer.copilot_options({'model': peer.COPILOT_MODELS[0]['currentValue']})
    peer.write(peer.response(request, {'sessionId': session, 'configOptions': options}))
    # Without the CLI's account command edi reads the account from the auth status alone, so every
    # prompt the test sees is a message of the conversation.
    commands = [{'name': skill, 'description': 'Bundled skill'} for skill in skills]
    peer.acp_update(session, sessionUpdate='available_commands_update', availableCommands=commands)


def copilot(argv, identity, skills, resources):
    port = int(os.environ['EDI_PROVIDER_TEST_PORT'])
    test = resources.enter_context(socket.create_connection(('127.0.0.1', port)))
    threading.Thread(target=print_answers, args=(test,), daemon=True).start()
    opened = 0
    for line in iter(sys.stdin.readline, ''):
        request = json.loads(line)
        method = request.get('method')
        if method in {'session/prompt', 'session/cancel'}:
            test.sendall(line.encode())
        elif method == 'initialize':
            result = peer.copilot_initialize(argv, identity, request.get('params', {}), '')
            peer.write(peer.response(request, result))
        elif method == 'session/new':
            opened += 1
            open_session(argv, request, skills, resources, opened)
        elif method and 'id' in request:
            error = {'code': -32601, 'message': 'Method not found'}
            peer.write({'jsonrpc': '2.0', 'id': request['id'], 'error': error})


if __name__ == '__main__':
    peer.copilot = copilot
    peer.main()
