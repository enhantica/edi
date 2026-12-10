# SPDX-License-Identifier: BSD-3-Clause
"""Open a project in the desktop app and capture each scripted state."""

import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# A step that waits for a running fit's progress is captured at once: the moving bar never settles.
RUNNING_WAITS = ('wait-files:', 'wait-iteration:', 'wait-joint-')
INFO_LOG = re.compile(r'^\d\d:\d\d:\d\d\.\d{3}\s+\+\s*\S+\s+(?:DEBUG|INFO)\s+')


def _positive_int(value: str) -> int:
    count = int(value)
    if not 0 < count <= 2_147_483_647:
        raise argparse.ArgumentTypeError('expected a positive 32-bit integer')
    return count


def _workflow(args: argparse.Namespace, actions: list[str], open_action: str):
    steps = []

    def add(name: str, *step_actions: str) -> None:
        steps.append({'id': f'{len(steps):02d}-{name}', 'actions': step_actions})

    opening = [open_action, f'appBar.tab.{args.page}']
    if args.tab:
        opening.append(f'sideBar.tab.{args.tab.removeprefix("sideBar.tab.")}')
    add('opened', *opening)
    for action in actions:
        if action in {'statusBar.fit.button', 'start-fit'} or action.startswith(RUNNING_WAITS):
            add('step', action, 'capture-now')
        else:
            add('step', action)
    if args.fit:
        add('fit-started', 'start-fit', 'capture-now')
    if args.wait_files is not None:
        add('scan-progress', f'wait-files:{args.wait_files}', 'capture-now')
    if args.fit:
        add('fit-finished', 'wait-fit')
    if not args.fit and args.wait_files is not None:
        add('final', 'capture-now')
    else:
        add('final')
    return steps


def _capture(app: Path, output: Path, script: Path, *, cold_cache: bool) -> int:
    launcher = [
        'bash',
        '-c',
        'source tools/ci/app-platform.sh; app_capture_platform app-try && "$@"',
        'app-try',
        str(app),
        '--demo',
        str(output),
        '--demo-script',
        str(script),
    ]
    headless_gl = sys.platform.startswith('linux') and not os.getenv('QT_QPA_PLATFORM')
    if headless_gl and not (
        os.getenv('CONDA_PREFIX') and shutil.which('weston') and shutil.which('Xwayland')
    ):
        launcher[:0] = ['pixi', 'run', '--locked', '-e', 'app', '--']

    log_path = output / 'app.log'
    print(f'Output directory: {output}', flush=True)
    with tempfile.TemporaryDirectory(prefix='edi-try-run-') as scratch, log_path.open('wb') as log:
        env = os.environ | {'TMPDIR': scratch}
        if headless_gl:
            env['XDG_RUNTIME_DIR'] = scratch
        if cold_cache:
            env['EDI_CACHE_DIR'] = str(Path(scratch) / 'download-cache')
        with subprocess.Popen(
            launcher, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT
        ) as app_run:
            for line in app_run.stdout:
                log.write(line)
                if not INFO_LOG.match(line.decode(errors='replace')):
                    sys.stdout.buffer.write(line)
                    sys.stdout.buffer.flush()
            status = app_run.wait()

    print(f'App log: {log_path}')
    for path in sorted(output.glob('*.png')):
        print(path)
    return status


def main() -> int:
    parser = argparse.ArgumentParser(prog='tools/app/try.sh', description=__doc__)
    parser.add_argument('target', metavar='example-id | project-folder')
    parser.add_argument(
        '--page',
        choices=('analysis', 'experiment', 'structure', 'project', 'report'),
        default='project',
    )
    parser.add_argument('--tab', metavar='SIDEBAR-TAB')
    parser.add_argument('--cold-cache', action='store_true')
    parser.add_argument('--steps', default='', metavar='ACTIONS')
    parser.add_argument('--wait-files', type=_positive_int, metavar='N')
    parser.add_argument('--fit', action='store_true')
    parser.add_argument('--out', type=Path, metavar='DIR')
    args = parser.parse_args()

    try:
        actions = shlex.split(args.steps)
    except ValueError as error:
        parser.error(f'--steps: {error}')
    if '' in actions:
        parser.error('--steps contains an empty action')
    target = Path(args.target).expanduser()
    if target.is_dir():
        open_action = f'open-project:{target.resolve()}'
    elif re.fullmatch(r'[a-z0-9][a-z0-9_-]*', args.target):
        cli_project = ROOT / 'docs/user/cli' / args.target / 'project/project.edi'
        action = 'open-cli-project' if cli_project.is_file() else 'open-example'
        open_action = f'{action}:{args.target}'
    else:
        parser.error(f'project folder does not exist: {target}')

    app = Path(os.environ.get('EDI_DOCS_APP') or ROOT / 'build/app/app/edi_app')
    app = app.expanduser().resolve()
    if not app.is_file() or not os.access(app, os.X_OK):
        parser.error(
            'build the desktop app first (pixi run -e app app-build), or set EDI_DOCS_APP'
        )

    output = (
        args.out.expanduser().resolve() if args.out else Path(tempfile.mkdtemp(prefix='edi-try-'))
    )
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        parser.error(f'choose an empty output directory: {output}')

    steps = _workflow(args, actions, open_action)
    script = output / 'workflow.js'
    with script.open('x', encoding='utf-8') as workflow_file:
        workflow_file.write(
            f'({{schema: 2, build: function () {{ return {json.dumps(steps, indent=2)}; }} }})\n'
        )
    status = _capture(app, output, script, cold_cache=args.cold_cache)
    if status == 0 and any(not (output / f'{step["id"]}.png').is_file() for step in steps):
        print('The app exited without writing all captures.', file=sys.stderr)
        return 1
    return status if status >= 0 else 128 - status


if __name__ == '__main__':
    try:
        sys.exit(main())
    except OSError as error:
        sys.exit(f'app-try: {error}')
