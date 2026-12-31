# SPDX-License-Identifier: BSD-3-Clause
"""A web file whose server refuses for a moment is asked for again."""

import socket
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.error import URLError

import pytest
from edi import _collection  # noqa: PLC2701 - the transports under test

BODY = bytes(range(256)) * 20


class Server(ThreadingHTTPServer):
    """Gives each request the next of ``answers``: a status, or 'broken' for half a body."""

    daemon_threads = True

    def __init__(self):
        super().__init__(('127.0.0.1', 0), Handler)
        self.answers = []
        self.headers = {}
        self.asked = 0

    @property
    def url(self):
        return f'http://127.0.0.1:{self.server_port}/scan.dat'


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        server = self.server
        server.asked += 1
        answer = server.answers.pop(0) if len(server.answers) > 1 else server.answers[0]
        broken = answer == 'broken'
        body = BODY if broken or answer == 200 else b'try later'
        status = 200 if broken else answer
        asked = self.headers.get('Range')
        if asked and status == 200:
            first, last = (int(end) for end in asked.removeprefix('bytes=').split('-'))
            body, status = BODY[first : last + 1], 206
        self.send_response(status)
        if status == 206:
            self.send_header('Content-Range', f'bytes {first}-{last}/{len(BODY)}')
        for name, value in server.headers.items():
            self.send_header(name, value)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body[: len(body) // 2] if broken else body)

    def log_message(self, *_):
        pass


@pytest.fixture
def server(monkeypatch):
    monkeypatch.setenv('no_proxy', '127.0.0.1')
    with Server() as running:
        thread = threading.Thread(target=running.serve_forever, kwargs={'poll_interval': 0.01})
        thread.start()
        yield running
        running.shutdown()
        thread.join()


@pytest.fixture
def pauses(monkeypatch):
    waited = []
    monkeypatch.setattr(_collection, '_sleep', waited.append)
    return waited


def whole(url, _):
    body, why, outage = _collection._transport(url, len(BODY))
    return body, why, outage


def part(url, _):
    body, _, _, why, outage = _collection._range_transport(url, 0, len(BODY) - 1)
    return body, why, outage


def file(url, folder):
    path = folder / 'scan.dat'
    written, why, outage = _collection._file_transport(url, str(path), len(BODY))
    return None if written is None else path.read_bytes(), why, outage


WAYS = pytest.mark.parametrize('read', [whole, part, file])
LINKED = pytest.mark.parametrize('read', [part, file])


@LINKED
@pytest.mark.parametrize('refusal', [429, 503, 'broken'])
def test_a_file_refused_twice_is_read_at_the_third_try(server, pauses, tmp_path, read, refusal):
    server.answers = [refusal, refusal, 200]
    assert read(server.url, tmp_path) == (BODY, '', False)
    assert server.asked == 3
    assert pauses == [1, 3]


@LINKED
@pytest.mark.parametrize(('status', 'outage'), [(429, False), (503, True)])
def test_a_file_always_refused_ends_with_the_last_answer(
    server, pauses, tmp_path, read, status, outage
):
    server.answers = [500, status]
    assert read(server.url, tmp_path) == (None, f'{server.url} answered {status}', outage)
    assert server.asked == 4
    assert pauses == [1, 3, 6]


@WAYS
@pytest.mark.parametrize('status', [403, 404])
def test_a_plain_refusal_is_not_asked_again(server, pauses, tmp_path, read, status):
    server.answers = [status]
    assert read(server.url, tmp_path) == (None, f'{server.url} answered {status}', False)
    assert (server.asked, pauses) == (1, [])


@pytest.mark.parametrize(('named', 'waited'), [('8', 8), ('3600', 10), ('0', 1), ('soon', 1)])
def test_the_server_may_name_the_pause(server, pauses, tmp_path, named, waited):
    server.answers = [503, 200]
    server.headers = {'Retry-After': named}
    assert file(server.url, tmp_path) == (BODY, '', False)
    assert pauses == [waited]


@pytest.mark.parametrize('status', [429, 503])
def test_a_collection_read_is_asked_once(server, pauses, status):
    # Its next location is tried instead of waiting for this one.
    server.answers = [status, 200]
    assert whole(server.url, None) == (None, f'{server.url} answered {status}', status == 503)
    assert (server.asked, pauses) == (1, [])


def test_a_body_over_its_limit_is_not_asked_again(server, pauses, tmp_path):
    server.answers = [200]
    path = str(tmp_path / 'scan.dat')
    assert _collection._transport(server.url, 100)[0] is None
    assert _collection._file_transport(server.url, path, 100)[0] is None
    assert (server.asked, pauses) == (2, [])


@WAYS
def test_a_server_that_does_not_answer_is_an_outage(pauses, tmp_path, read):
    with socket.socket() as closed:
        closed.bind(('127.0.0.1', 0))
        url = f'http://127.0.0.1:{closed.getsockname()[1]}/scan.dat'
        body, why, outage = read(url, tmp_path)
    assert (body, outage) == (None, True)
    assert why.startswith(url)
    assert pauses == []


@WAYS
@pytest.mark.parametrize(
    'failure',
    [TimeoutError('timed out'), URLError(TimeoutError('timed out'))],
    ids=['reading', 'connecting'],
)
def test_a_timeout_is_not_waited_for_again(monkeypatch, pauses, tmp_path, read, failure):
    asked = []

    def silent(request, **_):
        asked.append(request)
        raise failure

    monkeypatch.setattr('urllib.request.urlopen', silent)
    body, why, outage = read('http://127.0.0.1/scan.dat', tmp_path)
    assert (body, outage, len(asked), pauses) == (None, True, 1, [])
    assert 'timed out' in why


@pytest.mark.parametrize('read', [whole, file])
def test_a_missing_local_file_is_not_waited_for(pauses, tmp_path, read):
    body, _, outage = read(str(tmp_path / 'none.dat'), tmp_path)
    assert (body, outage, pauses) == (None, True, [])
