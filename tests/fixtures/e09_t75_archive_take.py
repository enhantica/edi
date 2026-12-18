"""A local producer archive and a recorded substitute for the Actions transport."""

import hashlib
import io
import json
import os
import sys
import tarfile
from pathlib import Path

from tests.fixtures.native_process import python_program

ROOT = Path(__file__).resolve().parents[2]
PIN = 'a7' * 20
TREE = 'b3' * 20
HEAD = 'c4' * 20
RECIPE = 'd5' * 32
PLATFORM = 'linux-64'
NAME = f'crysta-sdk-{PIN}-{PLATFORM}.tar.gz'
INDEX = f'edi-crysta-sdk-index-{PLATFORM}-{PIN}-{RECIPE}'


def archive_take(path):
    producer = path / 'producer'
    producer.mkdir()
    data = json.dumps({
        'source_sha': PIN,
        'source_tree': TREE,
        'platform': PLATFORM,
        'tested': {'cpp_tier': {'passed': 7, 'total': 7}, 'corpus': {'passed': 3, 'total': 3}},
    }).encode()
    with tarfile.open(producer / NAME, 'w:gz') as archive:
        member = tarfile.TarInfo('share/crysta-sdk/manifest.json')
        member.size = len(data)
        archive.addfile(member, io.BytesIO(data))
    digest = hashlib.sha256((producer / NAME).read_bytes()).hexdigest()
    (producer / (NAME + '.sha256')).write_text(f'{digest}  {NAME}\n')
    (producer / f'crysta-sdk-{PLATFORM}.json').write_text(
        json.dumps({
            'sha': PIN,
            'tree': TREE,
            'platform': PLATFORM,
            'archive_sha256': digest,
            'cpp_tests': '7/7',
            'corpus_cases': '3/3',
            'recipe': RECIPE,
            'run': 17,
            'attempt': 2,
            'job': f'crysta-sdk / crysta SDK · {PLATFORM}',
        })
    )
    bin_dir = path / 'bin'
    bin_dir.mkdir()
    python_program(
        bin_dir / 'gh',
        f"""
import json, os, shutil, sys
from pathlib import Path

root = Path(os.environ['ARCHIVE_FIXTURE'])
args = sys.argv[1:]
mode_file = root / 'mode'
mode = mode_file.read_text() if mode_file.exists() else ''
with (root / 'calls').open('a') as log:
    log.write(json.dumps(args) + '\\n')
if args == ['api', 'repos/example/edi/actions/workflows/crysta-pin.yml/runs?head_sha={HEAD}']:
    print(json.dumps({{'workflow_runs': [{{'status': 'completed'}}]}}))
elif args == ['api', 'repos/example/edi/actions/artifacts?name={INDEX}&per_page=100']:
    if mode == 'unreadable':
        sys.exit('index unavailable')
    name = 'another-recipe' if mode == 'wrong-index' else {INDEX!r}
    run = {{'id': 17, 'repository_id': 9, 'head_repository_id': 9}}
    print(json.dumps({{'artifacts': [
        {{'name': name, 'expired': False, 'workflow_run': run}}
    ]}}))
elif args[:7] == ['run', 'download', '17', '--repo', 'example/edi', '--name',
                  'edi-crysta-sdk-{PLATFORM}'] and len(args) == 9 and args[7] == '--dir':
    Path(args[8]).mkdir(parents=True, exist_ok=True)
    if mode in ('interrupted-once', 'interrupted'):
        (Path(args[8]) / {NAME!r}).write_bytes(b'interrupted archive')
        if mode == 'interrupted-once':
            mode_file.unlink()
        sys.exit('download interrupted')
    shutil.copytree(root / 'producer', args[8], dirs_exist_ok=True)
else:
    sys.exit('unexpected fixture operation: ' + repr(args))
""".lstrip(),
    )
    env = {
        **os.environ,
        'ARCHIVE_FIXTURE': str(path),
        'GITHUB_REPOSITORY': 'example/edi',
        'HEAD_SHA': HEAD,
        'GITHUB_RUN_ID': '57',
        'GITHUB_RUN_ATTEMPT': '1',
        'PATH': os.pathsep.join((str(bin_dir), os.environ['PATH'])),
    }
    return producer, env


def take_command(destination):
    # Freeze the independently supplied recipe and turn waits into immediate observations.
    code = (
        f'import sys; sys.path.insert(0, {str(ROOT / "tools/ci")!r}); '
        f'import crysta_archives as a; a.recipe = lambda: {RECIPE!r}; '
        'a.time.sleep = lambda seconds: None; a.DEADLINE = a.GRACE = -1; '
        'raise SystemExit(a.main())'
    )
    args = ['take', '--sha', PIN, '--archives', str(destination), PLATFORM]
    return [sys.executable, '-c', code, *args]


def calls(path):
    return [json.loads(line) for line in (path / 'calls').read_text().splitlines()]
