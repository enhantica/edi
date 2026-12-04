# SPDX-License-Identifier: BSD-3-Clause
"""Record pinned Motif build digests and chart contours with Motif's Pixi Python."""

import argparse
import hashlib
import io
import json
import subprocess
from pathlib import Path

from fontTools.ttLib import TTFont

STYLES = ('ed-solid', 'ed-light', 'ed-tech')
CHARTS = ('pattern', 'measured-data', 'meas-vs-calc', 'evolution', 'full-range', 'included-range')


def chart_axes(ttf, glyphs):
    with TTFont(io.BytesIO(ttf)) as font:
        names = font.getBestCmap()
        axes = {}
        for name in CHARTS:
            glyph = font['glyf'][names[glyphs[name]['codepoint']]]
            points, ends, flags = glyph.getCoordinates(font['glyf'])
            start = 0
            contours = []
            for end in ends:
                contour = [
                    [x, y, flag & 1]
                    for (x, y), flag in zip(
                        points[start : end + 1], flags[start : end + 1], strict=True
                    )
                ]
                contours.append(contour)
                start = end + 1
            floor = min(y for contour in contours for _, y, _ in contour)
            (lowest,) = [c for c in contours if any(y == floor for _, y, _ in c)]
            axes[name] = hashlib.sha256(
                json.dumps(lowest, separators=(',', ':')).encode()
            ).hexdigest()
    return axes


def reference(repo, revision):
    def git(*args):
        return subprocess.check_output(['git', '-C', str(repo), *args])

    commit = git('rev-parse', '--verify', f'{revision}^{{commit}}').decode().strip()
    glyphs = json.loads(git('show', f'{commit}:icons/glyphs.json'))['icons']
    paths = git('ls-tree', '-r', '-z', '--name-only', commit, '--', 'dist').decode().split('\0')
    build = {path: git('show', f'{commit}:{path}') for path in paths if path}
    return {
        'commit': commit,
        'glyphs': {name: row['codepoint'] for name, row in glyphs.items()},
        'sha256': {
            Path(path).name: hashlib.sha256(data).hexdigest() for path, data in build.items()
        },
        'chart_axes': {style: chart_axes(build[f'dist/{style}.ttf'], glyphs) for style in STYLES},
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
