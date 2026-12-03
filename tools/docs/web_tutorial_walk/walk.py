# SPDX-License-Identifier: BSD-3-Clause
"""Prepare a CI site and record the file evidence for a headed tutorial walk."""

import argparse
import base64
import hashlib
import json
import re
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path, PurePosixPath
from typing import Any

REPO = 'enhantica/edi'
ROOT = Path(__file__).resolve().parents[3]
TUTORIALS = 'app/tutorials'
CELL_A = re.compile(rb'(?m)^(_cell\.length_a[ \t]+)(-?\d+(?:\.\d+)?)')
PICKERS = {
    'project.saveAs.folder': 'Save project as > As project folder…',
    'project.saveAs.zip': 'Save project as > As project zip…',
    'project.load.folder': 'Load project > Open project folder…',
    'project.load.zip': 'Load project > Open project zip…',
    'appBar.button.save': 'Save',
}


def _run(*arguments: str) -> str:
    return subprocess.check_output(arguments, cwd=ROOT, text=True)


def _api(path: str) -> dict[str, Any]:
    return json.loads(_run('gh', 'api', f'repos/{REPO}/{path}'))


def _pages(path: str) -> list[dict[str, Any]]:
    return json.loads(_run('gh', 'api', f'repos/{REPO}/{path}', '--paginate', '--slurp'))


def _write_json(path: Path, data: dict[str, Any]) -> None:
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')


def _prepare(run_id: int, branch: str, head: str, output: Path) -> None:
    run_info = _api(f'actions/runs/{run_id}')
    if (
        run_info['name'] != 'Tests'
        or run_info['head_branch'] != branch
        or run_info['head_sha'] != head
    ):
        raise ValueError(f'{run_id} is not a Tests run for {branch} at {head}')
    attempt = run_info['run_attempt']
    jobs = [
        job
        for response in _pages(f'actions/runs/{run_id}/attempts/{attempt}/jobs')
        for job in response['jobs']
        if job['name'] in {'app · WebAssembly', 'build · WebAssembly'}
    ]
    if len(jobs) != 1 or jobs[0]['conclusion'] != 'success':
        raise ValueError(f'WebAssembly job is not green in run {run_id}, attempt {attempt}')
    job = jobs[0]
    [upload] = [step for step in job['steps'] if step['name'] == 'Upload the site']
    artifacts = [
        artifact
        for response in _pages(f'actions/runs/{run_id}/artifacts')
        for artifact in response['artifacts']
        if artifact['name'] == 'edi-webapp' and not artifact['expired']
    ]
    matching = [
        artifact
        for artifact in artifacts
        if upload['started_at'] <= artifact['created_at'] <= upload['completed_at']
    ]
    if upload['conclusion'] != 'success' or len(matching) != 1 or artifacts[0] != matching[0]:
        raise ValueError("the latest downloadable edi-webapp does not identify this job's upload")

    artifact = matching[0]
    output.mkdir()
    site = output / 'site'
    with tempfile.TemporaryDirectory(dir=output) as temp:
        archive = Path(temp) / 'site.zip'
        with archive.open('wb') as stream:
            subprocess.run(
                [
                    'gh',
                    'api',
                    '--allow-escape-sequences',
                    f'repos/{REPO}/actions/artifacts/{artifact["id"]}/zip',
                ],
                cwd=ROOT,
                stdout=stream,
                check=True,
            )
        if 'sha256:' + _digest(archive) != artifact.get('digest'):
            raise ValueError(f'edi-webapp artifact {artifact["id"]} failed its SHA-256 check')
        with zipfile.ZipFile(archive) as packed:
            packed.extractall(site)
    build_info = (site / 'BUILD-INFO.txt').read_text(encoding='utf-8')
    match = re.search(r'^edi: .*[-]g([0-9a-f]+)(?:$|\s)', build_info, re.MULTILINE)
    if not match:
        raise ValueError('BUILD-INFO.txt does not identify the compiled edi commit')
    compiled = _api(f'commits/{match[1]}')
    compiled_parents = {parent['sha'] for parent in compiled['parents']}
    if run_info['head_sha'] not in compiled_parents | {compiled['sha']}:
        raise ValueError('the compiled commit does not match the run head or its PR merge')
    _plan(compiled['sha'], output / 'lessons')
    _write_json(
        output / 'producer.json',
        {
            'url': run_info['html_url'],
            'branch': branch,
            'head': run_info['head_sha'],
            'compiled_commit': compiled['sha'],
            'compiled_tree': compiled['commit']['tree']['sha'],
            'attempt': attempt,
            'job': job['id'],
            'artifact': artifact,
            'build_info': build_info,
        },
    )


def _tutorial_json(ref: str, path: str, *, local: bool) -> dict[str, Any]:
    if local:
        return json.loads(_run('git', 'show', f'{ref}:{TUTORIALS}/{path}'))
    content = _api(f'contents/{TUTORIALS}/{path}?ref={ref}')
    return json.loads(base64.b64decode(content['content']))


def _plan(ref: str, output: Path) -> None:
    local = (
        subprocess.run(
            ['git', 'cat-file', '-e', f'{ref}^{{commit}}'],
            cwd=ROOT,
            check=False,
            capture_output=True,
        ).returncode
        == 0
    )
    if not local and not re.fullmatch(r'[0-9a-f]{40}', ref):
        raise ValueError('use a local Git ref or the full compiled commit SHA')
    manifest = _tutorial_json(ref, 'manifest.json', local=local)
    lessons = manifest if isinstance(manifest, list) else manifest['tutorials']
    output.mkdir(parents=True, exist_ok=True)
    for lesson in lessons:
        if not lesson['id'].startswith('lesson-'):
            continue
        cards = []
        preceding_picker = ''
        pages = _tutorial_json(ref, lesson['tour'], local=local)['pages']
        for card in (card for page in pages for card in page['steps']):
            title = card['title']
            picker = PICKERS.get(card.get('target'))
            checks = card.get('check', '').split(';')
            for check in checks:
                predicate, _, name = check.partition(':')
                if predicate in {'saved-as', 'opened', 'opened-local'}:
                    route = picker or preceding_picker
                    if not route:
                        raise ValueError(f'{lesson["id"]}: no picker for {title}')
                    cards.append({
                        'title': title,
                        'route': route,
                        'check': predicate,
                        'name': name,
                        'instruction': card['text'],
                    })
            if picker == 'Save':
                cards.append({
                    'title': title,
                    'route': picker,
                    'check': 'save',
                    'instruction': card['text'],
                })
            if lesson['id'] == 'lesson-7.3' and title == 'Compare the measured data':
                cards.append({
                    'title': title,
                    'route': 'Host Python',
                    'check': 'verify-opened-folder',
                    'name': 'lbco_ai',
                    'instruction': card['text'],
                })
            preceding_picker = picker
        if cards:
            lesson_dir = output / lesson['id'].removeprefix('lesson-')
            lesson_dir.mkdir(exist_ok=True)
            _write_json(
                lesson_dir / 'cards.json',
                {
                    'ref': ref,
                    'title': lesson['title'],
                    'requires_desktop_assistant': lesson.get('requiresAssistant', False),
                    'cards': cards,
                },
            )


def _digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def _snapshot(path: Path) -> dict[str, Any]:
    if path.is_dir():
        members = {
            file.relative_to(path).as_posix(): _digest(file)
            for file in sorted(path.rglob('*'))
            if file.is_file()
        }
        archive_digest = None
    else:
        with zipfile.ZipFile(path) as archive:
            members = {
                entry.filename: hashlib.sha256(archive.read(entry)).hexdigest()
                for entry in archive.infolist()
                if not entry.is_dir()
            }
        archive_digest = _digest(path)
    if any(member.endswith('.crswap') for member in members):
        raise ValueError(f'{path} still has a browser write in progress')
    empty = hashlib.sha256(b'').hexdigest()
    if not any(
        PurePosixPath(member).name == 'project.edi' and digest != empty
        for member, digest in members.items()
    ):
        raise ValueError(f'{path} does not contain a populated project.edi')
    return {'path': str(path.resolve()), 'archive_sha256': archive_digest, 'members': members}


def _folder_control(source: Path, destination: Path) -> None:
    _snapshot(source)
    if destination.exists() or destination.name != source.name:
        raise ValueError('choose a fresh destination folder with the same basename')
    for structure in sorted((source / 'structures').glob('*.edi')):
        data = structure.read_bytes()
        changed, count = CELL_A.subn(
            lambda match: match[1] + f'{float(match[2]) + 0.1:.6f}'.encode(),
            data,
            count=1,
        )
        if count:
            shutil.copytree(source, destination)
            (destination / structure.relative_to(source)).write_bytes(changed)
            return
    raise ValueError('no structure with a cell length a to change')


def main() -> None:
    """Run one stage of the browser walk."""
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    site = commands.add_parser('prepare')
    site.add_argument('run', type=int)
    site.add_argument('branch')
    site.add_argument('head', help='full expected Tests run head SHA')
    site.add_argument('output', type=Path)
    inventory = commands.add_parser('plan')
    inventory.add_argument('ref')
    inventory.add_argument('output', type=Path)
    evidence = commands.add_parser('snapshot')
    evidence.add_argument('project', type=Path)
    evidence.add_argument('output', type=Path)
    control = commands.add_parser('folder-control')
    control.add_argument('source', type=Path)
    control.add_argument('destination', type=Path)
    args = parser.parse_args()
    if args.action == 'prepare':
        _prepare(args.run, args.branch, args.head, args.output.resolve())
    elif args.action == 'plan':
        _plan(args.ref, args.output)
    elif args.action == 'snapshot':
        _write_json(args.output, _snapshot(args.project))
    else:
        _folder_control(args.source, args.destination)


if __name__ == '__main__':
    main()
