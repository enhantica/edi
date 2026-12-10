"""Serve authored online data responses on a loopback port."""

import threading
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


@contextmanager
def serve_online_files(*, held_responses=None):
    payloads = {}
    requests = []
    faults = {}
    offline = threading.Event()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append((self.path, self.headers.get('Range')))
            hold = held_responses.get(self.path) if held_responses else None
            if hold is not None:
                entered, release = hold
                entered.set()
                if not release.wait(20):
                    self.send_error(503)
                    return
            if offline.is_set():
                self.send_error(503)
                return
            body = payloads.get(self.path)
            if body is None:
                self.send_error(404)
                return
            mode = faults.get(self.path)
            reply_range = self.headers.get('Range')
            if reply_range and mode in {'ranges', 'wrong-range', 'bad-block'}:
                start, end = map(int, reply_range.removeprefix('bytes=').split('-'))
                if mode == 'wrong-range':
                    end -= 1
                length = len(body)
                body = body[start : end + 1]
                if mode == 'bad-block':
                    body = bytes([body[0] ^ 1]) + body[1:]
                self.send_response(206)
                self.send_header('Content-Range', f'bytes {start}-{end}/{length}')
            else:
                self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            if faults.get(self.path) == 'interrupt':
                body = body[: len(body) // 2]
            self.wfile.write(body)

        def log_message(self, _format, *_args):
            pass

    with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
        worker = threading.Thread(target=server.serve_forever, kwargs={'poll_interval': 0.02})
        worker.start()
        try:
            yield f'http://127.0.0.1:{server.server_port}', payloads, requests, faults, offline
        finally:
            server.shutdown()
            worker.join()
