# SPDX-License-Identifier: BSD-3-Clause
"""Serve a packed edi browser artifact on the loopback interface."""

import http.server
import sys
from functools import partial
from pathlib import Path


class _IsolatedSite(http.server.SimpleHTTPRequestHandler):
    def end_headers(self) -> None:
        """Keep the loopback document and its workers cross-origin isolated."""
        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        super().end_headers()


site = Path(sys.argv[1]).resolve(strict=True)
port_file = Path(sys.argv[2])
for name in ('index.html', 'build.json', 'BUILD-INFO.txt'):
    if not (site / name).is_file():
        raise SystemExit(f'missing packed site file {name}')
handler = partial(_IsolatedSite, directory=str(site))
with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
    port_file.write_text(f'{server.server_port}\n', encoding='ascii')
    print(f'Serving {site} on loopback port {server.server_port}', flush=True)
    server.serve_forever()
