"""Serve authored online data responses on a loopback port."""

import os
import ssl
import subprocess
import sys
import threading
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


def github_loopback_tls(directory):
    """Make a temporary TLS identity for the native GitHub download fixture."""
    relative = 'Library/bin/openssl.exe' if os.name == 'nt' else 'bin/openssl'
    openssl = Path(sys.prefix) / relative
    config = directory / 'openssl.cnf'
    certificate = directory / 'certificate.pem'
    key = directory / 'key.pem'
    config.write_text(
        '[req]\ndistinguished_name = fixture_name\n[fixture_name]\n', encoding='utf-8'
    )
    subprocess.run(
        [
            str(openssl),
            'req',
            '-config',
            str(config),
            '-batch',
            '-x509',
            '-newkey',
            'rsa:2048',
            '-noenc',
            '-days',
            '1',
            '-subj',
            '/CN=raw.githubusercontent.com',
            '-addext',
            'subjectAltName=DNS:raw.githubusercontent.com',
            '-addext',
            'basicConstraints=critical,CA:TRUE',
            '-addext',
            'keyUsage=critical,digitalSignature,keyEncipherment,keyCertSign',
            '-keyout',
            str(key),
            '-out',
            str(certificate),
        ],
        capture_output=True,
        check=True,
        timeout=10,
    )
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certificate, key)
    return context, certificate


@contextmanager
def serve_online_files(*, github_tls=None):
    payloads = {}
    requests = []
    faults = {}
    offline = threading.Event()

    class Handler(BaseHTTPRequestHandler):
        def do_CONNECT(self):
            # Only the test server answers this tunnel. It never connects upstream.
            if github_tls is None or self.path != 'raw.githubusercontent.com:443':
                self.send_error(403)
                return
            self.send_response_only(200, 'Connection established')
            self.end_headers()
            self.wfile.flush()
            self.rfile.close()
            self.wfile.close()
            self.request = github_tls.wrap_socket(self.connection, server_side=True)
            self.setup()
            self.close_connection = False

        def do_GET(self):
            requests.append((self.path, self.headers.get('Range')))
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
