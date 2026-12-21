"""Record source regression pins from the commits that changed their contract."""

import hashlib
import json
import re
import subprocess
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def committed(revision, path):
    return subprocess.check_output(['git', 'show', f'{revision}:{path}'], cwd=ROOT)


def generate():
    baseline = json.loads((HERE / 'baseline.json').read_text())
    specs = {
        'gui_commit': ('cmake/EdiGuiBase.cmake', '07fb53050'),
        # The pin as it stands: it moves more often than this record.
        'sdk_tag': ('pixi.toml', None),
        'docs/dev/adrs/0038-colour-schemes-and-their-rules.md': (
            'docs/dev/adrs/0038-colour-schemes-and-their-rules.md',
            'ec5876097',
        ),
        'docs/dev/adrs/0041-scan-pattern-views.md': (
            'docs/dev/adrs/0041-scan-pattern-views.md',
            '34d58575a',
        ),
        'core/include/edi/background_estimate.hpp': (
            'core/include/edi/background_estimate.hpp',
            '1a6917102',
        ),
    }
    updates = {}
    for key, (path, revision) in specs.items():
        if revision is None:
            commit, content = None, (ROOT / path).read_bytes()
        else:
            commit = subprocess.check_output(
                ['git', 'rev-parse', f'{revision}^{{commit}}'], cwd=ROOT, text=True
            ).strip()
            content = committed(commit, path)
        if key == 'gui_commit':
            after = (
                re
                .search(rb'(?m)^set\(EDI_GUI_COMPONENTS_SHA\s+([0-9a-f]{40})\)', content)
                .group(1)
                .decode()
            )
        elif key == 'sdk_tag':
            config = tomllib.loads(content.decode())
            after = 'build-' + config['activation']['env']['CRYSTA_COMMIT']
        else:
            after = hashlib.sha256(content).hexdigest()
        before = baseline[key] if key in baseline else baseline['preserved_files'][key]
        updates[key] = {'before': before, 'after': after, 'source_commit': commit, 'path': path}
    (HERE / 'source_updates.json').write_text(json.dumps(updates, indent=2) + '\n')


if __name__ == '__main__':
    generate()
