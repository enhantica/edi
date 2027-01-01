# SPDX-License-Identifier: BSD-3-Clause
"""Freeze catalogue regression pins from a clean checkout with no fit execution."""

import hashlib
import json
import re
import subprocess
from pathlib import Path

import yaml

from tests.fixtures.metadata_transition import descent_sources, example_constraints
from tools.testing.project_fixtures import FIXTURES, fixture_case

ROOT = Path(__file__).resolve().parents[3]
REGISTRY = Path('docs/user/cli/projects.yml')
PINS = Path(__file__).with_name('fit-regression.json')
PRESENTATION = re.compile(rb'(?m)^_metadata\.(?:title|description)[ \t]+[^\r\n]*\r?\n')


def project_digest(folder):
    digest = hashlib.sha256()
    for tree in ('project', 'data'):
        for file in sorted((folder / tree).rglob('*')):
            if file.is_file():
                relative = file.relative_to(folder).as_posix()
                payload = example_constraints.previous_content(file.read_bytes())
                if relative == 'project/project.edi':
                    payload = PRESENTATION.sub(b'', payload)
                if folder.name in descent_sources.CASES and relative.endswith('analysis.edi'):
                    payload = descent_sources.before_rename(payload)  # Auto is Combined now
                digest.update(relative.encode() + b'\0' + hashlib.sha256(payload).digest())
    return digest.hexdigest()


def result_digest(data):
    record = json.loads(data)
    return hashlib.sha256(json.dumps(record, sort_keys=True).encode()).hexdigest()


def freeze():
    if subprocess.check_output(
        ['git', 'status', '--porcelain', '--', str(REGISTRY.parent), str(FIXTURES)],
        cwd=ROOT,
        text=True,
    ).strip():
        raise SystemExit('Freeze only the example files in a clean, committed checkout')
    base = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    rows = yaml.safe_load((ROOT / REGISTRY).read_text(encoding='utf-8'))['projects']
    projects = {}
    for row in rows:
        if row.get('user-facing') or row.get('app-only'):
            case = row['id']
            folder = fixture_case(case)  # the copy the tests read, not the live example
            projects[case] = {
                'project': project_digest(folder),
                'expected': result_digest((folder / 'expected.json').read_bytes()),
                'executing': row['executing'],
                'offline': row.get('offline', False),
            }
    PINS.write_text(json.dumps({'base': base, 'projects': projects}, indent=2) + '\n')


if __name__ == '__main__':
    freeze()
