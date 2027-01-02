"""Time the same scan in the last released app and in the current one, by turns.

Usage: measure.py <released app folder> <current edi_app> <evidence.json>
"""

import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from tests.fixtures.fast_ci.processes import stop_observer_tree
from tests.fixtures.scan_pair.oracle import MOST_PAIRS, quiet

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project'
CONTRACT = json.loads(Path(__file__).with_name('interface.json').read_text())
DRIVER = 'app/src/demo_driver.cpp'
BUILD_MARKER = re.compile(
    rb'edi-build-commit:([0-9a-f]{40})([^\n]*)\n'
)  # as app_test_artifact.py reads it
# No pair is begun later than this after the first, so the job's own limit is never reached.
LATEST_PAIR_SECONDS = 720
# What decides when the clock starts and stops, and that all the files were fitted.
TIMED = ('timed_fit_then', 'delay_then_record', 'drawn_then', 'record_time', 'scan_work')


def timing_code(commit):
    """The digest of the functions that time a fit, as they were at a commit."""
    source = subprocess.check_output(
        ['git', '-C', str(ROOT), 'show', f'{commit}:{DRIVER}'], text=True
    )
    found = [
        re.search(rf'^\S[^\n]*DemoDriver::{name}\(.*?^}}', source, re.MULTILINE | re.DOTALL)
        for name in TIMED
    ]
    if None in found:
        raise ValueError(f'{DRIVER} at {commit} lacks one of its timing functions')
    return hashlib.sha256('\n'.join(match[0] for match in found).encode()).hexdigest()


def released(folder):
    folder = Path(folder).resolve()
    inputs = json.loads((folder / 'build-inputs.json').read_text())
    binary = folder / 'bin/EasyDiffraction'
    return binary, {
        'release': inputs['release_version'],
        'edi_commit': inputs['edi_commit'],
        'binary_sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
        'timing_sha256': timing_code(inputs['edi_commit']),
    }


def built(binary):
    binary = Path(binary).resolve()
    content = binary.read_bytes()
    marks = set(BUILD_MARKER.findall(content))
    if len(marks) != 1:
        raise ValueError('The current app must name the one commit it was built from')
    ((commit, changed),) = marks
    if changed:
        raise ValueError('The current app was built from a changed checkout')
    return binary, {
        'release': '',
        'edi_commit': commit.decode(),
        'binary_sha256': hashlib.sha256(content).hexdigest(),
        'timing_sha256': timing_code(commit.decode()),
    }


def context():
    head = (
        os.environ.get('GITHUB_SHA')
        or subprocess.check_output(
            ['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True
        ).strip()
    )
    return {
        'run_id': os.environ.get('GITHUB_RUN_ID', 'local'),
        'attempt': os.environ.get('GITHUB_RUN_ATTEMPT', '1'),
        'head': head,
    }


def input_digest(root):
    result = hashlib.sha256()
    for path in sorted(root.rglob('*')):
        if path.is_file():
            result.update(path.relative_to(root).as_posix().encode() + b'\0')
            result.update(path.read_bytes())
    return result.hexdigest()


def environment():
    return {
        'OMP_NUM_THREADS': '1',
        'OMP_WAIT_POLICY': 'passive',
        'OPENBLAS_NUM_THREADS': '1',
        'QT_QPA_PLATFORM': 'cocoa' if platform.system() == 'Darwin' else 'offscreen',
        'QT_QUICK_BACKEND': 'software',
    }


def cycle(binary, receipt, source, destination, host, settings):
    shutil.copytree(source, destination)
    copied_digest = input_digest(destination)
    output = destination.parent / (destination.name + '-demo')
    output.mkdir()
    arguments = ['--demo', '--demo-only', CONTRACT['scenario']]
    command = [str(binary), '--demo', str(output), *arguments[1:]]
    started = time.monotonic_ns()
    with (
        (output / 'stdout.log').open('wb') as stdout,
        (output / 'stderr.log').open('wb') as stderr,
    ):
        process = subprocess.Popen(
            command,
            env={**os.environ, **settings, 'EDI_DEMO_PERF_PROJECT': str(destination)},
            stdout=stdout,
            stderr=stderr,
            start_new_session=True,
        )
        try:
            code = process.wait(timeout=CONTRACT['timeout_seconds'])
        except subprocess.TimeoutExpired:
            stop_observer_tree(process)
            raise
    finished = time.monotonic_ns()
    if code:
        sys.stderr.write((output / 'stderr.log').read_text(errors='replace')[-4000:])
        raise ValueError(f'The timed scan failed in {binary}')
    timings = (output / 'timings.tsv').read_text()
    shutil.rmtree(destination)
    shutil.rmtree(output)
    return {
        'receipt': receipt,
        'files': sorted(path.name for path in (source / 'experiments/d20_scan').glob('*.dat')),
        'input_sha256': copied_digest,
        'host': host,
        'environment': settings,
        'command': arguments,
        'returncode': code,
        'timings_tsv': timings,
        'process_started_ns': started,
        'process_finished_ns': finished,
    }


def measure(baseline, candidate, output, work):
    if os.environ.get('EDI_DEMO_DELAY_MS'):
        raise ValueError('A real measurement leaves the artificial delay out')
    source = work / 'source'
    subprocess.run(
        [
            sys.executable,
            str(Path(__file__).with_name('strip_fit_state.py')),
            str(SOURCE),
            str(source),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    files = sorted(path.name for path in (source / 'experiments/d20_scan').glob('*.dat'))
    if len(files) != CONTRACT['file_count']:
        raise ValueError('The timed scan must keep all its files')
    host = {
        'node': platform.node(),
        'platform': platform.platform(),
        'affinity': sorted(os.sched_getaffinity(0)) if hasattr(os, 'sched_getaffinity') else None,
    }
    settings = environment()
    subjects = {'baseline': released(baseline), 'candidate': built(candidate)}
    warmups = {
        name: cycle(binary, receipt, source, work / ('warmup-' + name), host, settings)
        for name, (binary, receipt) in subjects.items()
    }
    pairs = []
    began = time.monotonic()
    while not quiet(pairs) and len(pairs) < MOST_PAIRS:
        if time.monotonic() - began > LATEST_PAIR_SECONDS:
            break
        index = len(pairs)
        order = ['baseline', 'candidate'] if index % 2 == 0 else ['candidate', 'baseline']
        pair = {'order': order}
        for name in order:
            binary, receipt = subjects[name]
            pair[name] = cycle(
                binary, receipt, source, work / f'pair-{index}-{name}', host, settings
            )
        pairs.append(pair)
    document = {
        'schema': CONTRACT['schema'],
        'context': context(),
        'host': host,
        'environment': settings,
        'input_sha256': input_digest(source),
        'files': files,
        'warmups': warmups,
        'pairs': pairs,
    }
    output = Path(output).resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='scan-pair-') as folder:
        measure(*sys.argv[1:4], Path(folder))
