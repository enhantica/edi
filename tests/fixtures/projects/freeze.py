# SPDX-License-Identifier: BSD-3-Clause
"""Copy test inputs and expected records from a Git revision."""

import argparse
import hashlib
import io
import json
import subprocess
import tarfile
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[3]
DESTINATION = Path(__file__).parent
CLI = Path('docs/user/cli')
APP = Path('app/examples')
LEGACY_APP_PROJECT = APP / 'pd-xray-cwl_lif/project'
EXTERNAL_REFERENCES = (
    CLI / 'pd-neut-cwl_lbco-hrpt/PROVENANCE.md',
    CLI / 'pd-neut-tof_ncaf-wish/PROVENANCE.md',
    CLI / 'pd-neut-tof_ho2bacuo5-wish/fullprof',
    CLI / 'pd-neut-tof_cecoal-polaris_chebyshev/fullprof/ls-fit.sum',
    CLI / 'pd-xray-cwl_latp-bm01_scan/PROVENANCE.md',
    CLI / 'pd-xray-cwl_pbso4-lab/PROVENANCE.md',
    CLI / 'pd-xray-cwl_sucrose-11bm/fullprof/le-bail.out',
    CLI / 'sc-neut-tof_taurine-senju/PROVENANCE.md',
)


def payload_paths(revision: str, cases: set[str]) -> list[str]:
    tracked = subprocess.check_output(
        ['git', 'ls-tree', '-r', '--name-only', revision, '--', str(CLI)], cwd=ROOT, text=True
    ).splitlines()
    payloads = {'project', 'project.h5', 'expected.json', 'data', 'scan'}
    return sorted({
        str(CLI.joinpath(*parts[:2]))
        for path in tracked
        if (parts := Path(path).relative_to(CLI).parts)[0] in cases
        and len(parts) > 1
        and parts[1] in payloads
    })


def freeze(revision: str) -> None:
    revision = subprocess.check_output(
        ['git', 'rev-parse', '--verify', f'{revision}^{{commit}}'], cwd=ROOT, text=True
    ).strip()
    for path in (CLI / 'projects.yml', APP / 'metadata.json', APP / 'tags.json'):
        (DESTINATION / path.name).write_bytes(
            subprocess.check_output(['git', 'show', f'{revision}:{path}'], cwd=ROOT)
        )
    rows = yaml.safe_load((DESTINATION / 'projects.yml').read_bytes())['projects']
    cases = {row['id'] for row in rows}
    cases.update(json.loads((DESTINATION / 'metadata.json').read_bytes())['examples'])
    archive = subprocess.check_output(
        [
            'git',
            'archive',
            revision,
            '--',
            *payload_paths(revision, cases),
            str(LEGACY_APP_PROJECT),
            *(str(path) for path in EXTERNAL_REFERENCES),
        ],
        cwd=ROOT,
    )
    projects = {}
    with tarfile.open(fileobj=io.BytesIO(archive)) as files:
        for member in files:
            if not member.isfile():
                continue
            source = Path(member.name)
            relative = source.relative_to(CLI if source.is_relative_to(CLI) else APP)
            case, *parts = relative.parts
            name = Path(*parts).as_posix()
            (DESTINATION / relative).parent.mkdir(parents=True, exist_ok=True)
            data = files.extractfile(member).read()
            (DESTINATION / relative).write_bytes(data)
            entry = projects.setdefault(case, {'directory': case, 'sha256': {}})
            entry['sha256'][name] = hashlib.sha256(data).hexdigest()
    manifest = {
        'source': revision,
        'projects': projects,
        'cli': [
            {key: row[key] for key in ('id', 'executing', 'offline', 'user-facing') if key in row}
            for row in rows
        ],
    }
    (DESTINATION / 'manifest.json').write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + '\n', encoding='utf-8'
    )


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('revision')
    freeze(parser.parse_args().revision)
