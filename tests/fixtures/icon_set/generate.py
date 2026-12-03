# SPDX-License-Identifier: BSD-3-Clause
"""Record glyph names, codepoints and font digests from the pinned Motif build."""

import argparse
import hashlib
import json
import subprocess
from pathlib import Path


def reference(repo, revision):
    def git(*args):
        return subprocess.check_output(['git', '-C', str(repo), *args])

    commit = git('rev-parse', '--verify', f'{revision}^{{commit}}').decode().strip()
    glyphs = json.loads(git('show', f'{commit}:icons/glyphs.json'))['icons']
    return {
        'commit': commit,
        'glyphs': {name: row['codepoint'] for name, row in glyphs.items()},
        'sha256': {
            f'{style}.{extension}': hashlib.sha256(
                git('show', f'{commit}:dist/{style}.{extension}')
            ).hexdigest()
            for style in ('ed-solid', 'ed-light', 'ed-tech')
            for extension in ('ttf', 'woff2')
        },
    }


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('motif', type=Path)
    parser.add_argument('commit')
    args = parser.parse_args()
    output = Path(__file__).with_name('reference.json')
    output.write_text(
        json.dumps(reference(args.motif, args.commit), indent=2, sort_keys=True) + '\n',
        encoding='utf-8',
    )
