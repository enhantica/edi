#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Write the app's Tutorials list: the three tours, then the learning path's lessons (ADR-0119).

The tours are written by tools/docs/interface_tours.py and kept as they are, each with its
estimated time beside its Tour tag; the lessons follow in their sections' order, each from its
record (tools/docs/lesson_pages.py). The per-example case tutorials were removed on 2026-12-02;
their old pages redirect to the lessons in docs/user/lessons/case-successors.yml.

    python tools/docs/app_builtin_tutorials.py          # write app/tutorials/manifest.json
    python tools/docs/app_builtin_tutorials.py --check  # refuse a manifest that differs
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import lesson_pages  # noqa: E402

MANIFEST = ROOT / 'app/tutorials/manifest.json'
# The tours, in the list's order.
BUILT_INS = ('interface', 'tour-sidebar', 'tour-preferences')


def build() -> dict:
    """The manifest: the tours, then every lesson."""
    current = json.loads(MANIFEST.read_text(encoding='utf-8'))
    kept = [entry for entry in current['tutorials'] if entry['id'] in BUILT_INS]
    tutorials = sorted(kept, key=lambda entry: BUILT_INS.index(entry['id']))
    # Each tour's estimated time beside its Tour tag (docs/user/lessons/timing.tsv).
    minutes = lesson_pages.minutes_by_id()
    for entry in tutorials:
        kept_tags = [t for t in entry.get('tags', []) if not t.startswith('time:')]
        entry['tags'] = (
            kept_tags[:1] + lesson_pages.time_tag(minutes.get(entry['id'])) + kept_tags[1:]
        )
    return {'schema': current['schema'], 'tutorials': tutorials + lesson_pages.builtin_entries()}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    text = json.dumps(build(), indent=2, ensure_ascii=False) + '\n'
    if args.check:
        if MANIFEST.read_text(encoding='utf-8') != text:
            print('app/tutorials/manifest.json differs from the tours and lessons; run me')
            return 1
        print('built-in tutorials match the tours and lessons')
        return 0
    MANIFEST.write_text(text, encoding='utf-8')
    print(f'wrote {MANIFEST.relative_to(ROOT)}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
