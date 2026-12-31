# SPDX-License-Identifier: BSD-3-Clause
"""Run the lesson notebooks against a qualified release wheel in a separate kernel."""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from render_package_index import REPOSITORY, WHEEL, gh_download, listed_wheels, sha256, versions

ROOT = Path(__file__).resolve().parents[1]
# Both qualification and public Pages run on the Linux x86-64 platform used by Colab.
TAG = 'linux_x86_64'
ARTIFACT_LIMIT = 2_000_000_000
QUALIFICATION_LIMIT = 8192
WHEEL_LIMIT = 128 * 1024 * 1024
DIGEST = re.compile(r'sha256:([0-9a-f]{64})')
# The publish run keeps the lessons it ran on the candidate wheel (release-publish.yml).
PUBLISH_WORKFLOW = 'release-publish.yml'
PUBLISH_LESSONS = 'release-lessons'
LESSONS = ROOT / 'build/lessons'
REQUIREMENTS = ROOT / 'website/lesson-requirements.txt'
SOURCE_SETTINGS = {
    'PYTHONPATH',
    'PYTHONHOME',
    'EDI_EXTENSION_DIR',
    'EDI_SOURCE_BUILD',
    'LD_LIBRARY_PATH',
    'DYLD_LIBRARY_PATH',
    'DYLD_FALLBACK_LIBRARY_PATH',
}


def checkout() -> str:
    """The commit whose lesson records the runner reads."""
    return subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()


def wheel_name(version: str) -> str:
    """The qualified Linux wheel filename for an exact release."""
    return f'easydiffraction-{version}-cp312-abi3-{TAG}.whl'


def staged(folder: Path) -> tuple[dict, Path]:
    """Select the wheel promoted from this checkout's exact qualification run."""
    release = json.loads((folder / 'release.json').read_text(encoding='utf-8'))
    if release['commit'] != checkout() or not versions.is_version(release['version']):
        raise ValueError(
            'The staged wheel does not name this candidate commit and release version'
        )
    sums = (folder / 'assets/SHA256SUMS').read_text(encoding='utf-8').splitlines()
    releases = {
        name: digest
        for line in sums
        for digest, name in [line.split(maxsplit=1)]
        if (match := WHEEL.fullmatch(name)) and match['version'] == release['version']
    }
    asset = folder / 'assets' / wheel_name(release['version'])
    return {**release, 'mode': 'candidate-wheel', 'wheels': releases}, asset


def installer_artifact(run_id: int, head: str) -> tuple[dict, str]:
    """Resolve the Linux delivery from the latest successful attempt of this dev candidate."""
    from promote import api  # noqa: PLC0415 - GitHub installer evidence, not used by Pages

    endpoint = f'actions/runs/{run_id}'
    run = api(REPOSITORY, endpoint)
    attempt = run.get('run_attempt')
    expected = {
        'id': run_id,
        'path': '.github/workflows/installers.yml',
        'head_branch': 'dev',
        'head_sha': head,
        'status': 'completed',
        'conclusion': 'success',
        'event': 'workflow_dispatch',
    }
    if (
        any(run.get(key) != value for key, value in expected.items())
        or (run.get('head_repository') or {}).get('full_name') != REPOSITORY
        or type(attempt) is not int
        or attempt < 1
    ):
        raise ValueError('The installer run is not successful for this exact dev candidate')
    jobs = api(REPOSITORY, f'{endpoint}/attempts/{attempt}/jobs?per_page=100')
    linux = [job for job in jobs['jobs'] if job['name'] == 'installer · Linux']
    if (
        jobs['total_count'] != len(jobs['jobs'])
        or [job['conclusion'] for job in linux] != ['success']
        or linux[0].get('head_sha') != head
    ):
        raise ValueError('The candidate attempt lacks a unique successful Linux installer job')
    listing = api(REPOSITORY, f'{endpoint}/artifacts?per_page=100')
    artifacts = [
        item
        for item in listing['artifacts']
        if item['name'] == f'installer-Linux-{attempt}' and item['expired'] is False
    ]
    if listing['total_count'] != len(listing['artifacts']) or len(artifacts) != 1:
        raise ValueError('The candidate attempt lacks a unique retained Linux delivery')
    item = artifacts[0]
    digest = DIGEST.fullmatch(item.get('digest') or '')
    size = item.get('size_in_bytes')
    if not digest or type(size) is not int or not 1 <= size <= ARTIFACT_LIMIT:
        raise ValueError('The candidate Linux delivery lacks a bounded, digest-verified archive')
    artifact = item['id']
    return {
        'run': run_id,
        'attempt': attempt,
        'artifact': artifact,
        'sha256': digest[1],
        'location': f'https://github.com/{REPOSITORY}/actions/runs/{run_id}/artifacts/{artifact}',
    }, f'repos/{REPOSITORY}/actions/artifacts/{artifact}/zip'


def installer_wheel(run_id: int, work: Path) -> tuple[dict, Path]:
    """Read the installer-qualified wheel directly, without staging for publication."""
    from promote import validate_wheel  # noqa: PLC0415 - reuse installer package validation

    head = checkout()
    provenance, endpoint = installer_artifact(run_id, head)
    archive = work / 'installer-Linux.zip'
    with archive.open('wb') as stream:
        subprocess.run(['gh', 'api', endpoint], stdout=stream, check=True, timeout=300)
    if archive.stat().st_size > ARTIFACT_LIMIT or sha256(archive) != provenance['sha256']:
        raise ValueError('The downloaded candidate Linux delivery does not match GitHub')
    proof_name = 'wheel-qualification.json'
    with zipfile.ZipFile(archive) as source:
        members = source.namelist()
        if len(set(members)) != len(members) or proof_name not in members:
            raise ValueError('The candidate Linux delivery has no unique wheel qualification')
        if source.getinfo(proof_name).file_size > QUALIFICATION_LIMIT:
            raise ValueError('The wheel qualification exceeds the receipt size limit')
        proof = source.read(proof_name)
        qualification = json.loads(proof)
        version = qualification['version']
        if not versions.is_version(version):
            raise ValueError('The qualified Linux wheel lacks a release version')
        name = wheel_name(version)
        if name not in members or not 1 <= source.getinfo(name).file_size <= WHEEL_LIMIT:
            raise ValueError('The candidate Linux delivery lacks the qualified wheel bytes')
        (work / proof_name).write_bytes(proof)
        with source.open(name) as contents, (work / name).open('xb') as target:
            shutil.copyfileobj(contents, target)
    archive.unlink()
    wheel = validate_wheel(work, version, head, 'linux-x86_64')
    return {
        'commit': head,
        'mode': 'candidate-wheel',
        'version': version,
        'wheels': {name: qualification['sha256']},
        'installer': provenance,
    }, wheel


def delivery_wheel(folder: Path, work: Path) -> tuple[dict, Path]:
    """The wheel of this run's Linux delivery, as the release plan's qualification run holds it.

    That run builds the wheel the release will publish, so the lessons run on it the day before.
    """
    from promote import validate_wheel  # noqa: PLC0415 - reuse installer package validation

    head = checkout()
    proof_path = folder / 'wheel-qualification.json'
    if not proof_path.is_file() or proof_path.stat().st_size > QUALIFICATION_LIMIT:
        raise ValueError('The Linux delivery has no bounded wheel qualification')
    proof = proof_path.read_bytes()
    qualification = json.loads(proof)
    version = qualification['version']
    if not versions.is_version(version):
        raise ValueError('The qualified Linux wheel lacks a release version')
    name = wheel_name(version)
    source = folder / name
    if not source.is_file() or not 1 <= source.stat().st_size <= WHEEL_LIMIT:
        raise ValueError('The Linux delivery lacks the qualified wheel bytes')
    (work / 'wheel-qualification.json').write_bytes(proof)
    shutil.copyfile(source, work / name)
    wheel = validate_wheel(work, version, head, 'linux-x86_64')
    return {
        'commit': head,
        'mode': 'candidate-wheel',
        'version': version,
        'wheels': {name: qualification['sha256']},
    }, wheel


def published(listing: Path, folder: Path) -> tuple[dict, Path]:
    """Read the latest stable publication and verify its version and tag commit."""
    pages = json.loads(listing.read_text(encoding='utf-8'))
    stable = [
        item
        for page in pages
        for item in page
        if not item['draft']
        and not item['prerelease']
        and versions.is_version(item['tag_name'][1:])
    ]
    if not stable:
        raise ValueError('No published stable release is available for the lesson notebooks')
    release = max(stable, key=lambda item: versions.version_key(item['tag_name'][1:]))
    tag = release['tag_name']
    expected = os.environ.get('EDI_DOCS_TAG')
    if expected and tag != expected:
        raise ValueError(f'The current stable release is {tag}, expected {expected}')
    version = tag[1:]
    gh_download(tag, 'release.json', folder)
    recorded = json.loads((folder / 'release.json').read_text(encoding='utf-8'))
    commit = json.loads(
        subprocess.check_output(['gh', 'api', f'repos/{REPOSITORY}/commits/{tag}'])
    )['sha']
    if (version, commit) != (recorded['version'], recorded['commit']):
        raise ValueError(f'The public release asset does not describe tag {tag} at {commit}')
    if expected and commit != checkout():
        raise ValueError(f'The notebook checkout does not match release tag {tag}')
    wheels = {name: digest for name, (_, digest) in listed_wheels([[release]]).items()}
    name = wheel_name(version)
    if name not in wheels:
        raise ValueError(f'The current stable release {tag} has no qualified Linux wheel')
    gh_download(tag, name, folder)
    return {**recorded, 'mode': 'released-wheel', 'wheels': wheels}, folder / name


def publish_lessons(work: Path) -> int | None:
    """Download the newest publish run's lessons; that run's id, or None when none keeps them."""
    from promote import api  # noqa: PLC0415 - GitHub run evidence, not used by Pages

    runs = api(REPOSITORY, f'actions/workflows/{PUBLISH_WORKFLOW}/runs?per_page=10')
    for run in runs['workflow_runs']:
        listing = api(REPOSITORY, f'actions/runs/{run["id"]}/artifacts?per_page=100')
        if any(
            item['name'] == PUBLISH_LESSONS and not item['expired']
            for item in listing['artifacts']
        ):
            folder = work / 'publish-lessons'
            subprocess.run(
                ['gh', 'run', 'download', str(run['id']), '--repo', REPOSITORY,
                 '--name', PUBLISH_LESSONS, '--dir', str(folder)],
                check=True,
                timeout=300,
            )  # fmt: skip
            return run['id']
    return None


def reuse(receipt: dict, folder: Path, run: int) -> str:
    """Take the publish run's lessons as the released wheel's: why not, or '' once taken.

    They count only when they ran at this commit on the very bytes the release published.
    """
    proof_path = folder / 'wheel-run.json'
    if not proof_path.is_file():
        return 'no lesson receipt'
    proof = json.loads(proof_path.read_text(encoding='utf-8'))
    lessons = proof.pop('lessons', [])
    name = wheel_name(receipt['version'])
    head = checkout()
    digest = receipt['wheels'].get(name)
    expected = ('candidate-wheel', receipt['version'], receipt['commit'], head, name, digest)
    ran = (
        proof.get('mode'),
        proof.get('version'),
        proof.get('commit'),
        proof.get('lesson_commit'),
        proof.get('wheel'),
        (proof.get('wheels') or {}).get(name),
    )
    if not digest or ran != expected or not lessons:
        return 'another wheel, version or commit'
    notebooks = {}
    for lesson in lessons:
        path = folder / f'{lesson}.ipynb'
        if not path.is_file():
            return f'{lesson} has no notebook'
        notebook = json.loads(path.read_text(encoding='utf-8'))
        if notebook.get('metadata', {}).get('edi_execution') != proof:
            return f'{lesson} ran under another record'
        notebooks[lesson] = notebook
    released = {
        'mode': 'released-wheel',
        'version': receipt['version'],
        'commit': receipt['commit'],
        'wheels': receipt['wheels'],
        'wheel': name,
        'lesson_commit': head,
        'ran_in': run,
    }
    LESSONS.mkdir(parents=True, exist_ok=True)
    for lesson, notebook in notebooks.items():
        notebook['metadata']['edi_execution'] = released
        text = json.dumps(notebook, ensure_ascii=False, indent=1) + '\n'
        (LESSONS / f'{lesson}.ipynb').write_text(text, encoding='utf-8')
    summary = json.dumps({**released, 'lessons': lessons}, indent=2) + '\n'
    (LESSONS / 'wheel-run.json').write_text(summary, encoding='utf-8')
    return ''


def install(python: Path, wheel: Path, env: dict, work: Path) -> None:
    """Install the pinned packages by their checksums, then the wheel with nothing further."""
    pip = [python, '-m', 'pip', 'install', '--only-binary=:all:']
    for what in (['--require-hashes', '-r', REQUIREMENTS], ['--no-index', wheel.resolve()]):
        subprocess.run([*pip, *what], env=env, check=True, cwd=work)


def install_and_run(receipt: dict, wheel: Path, work: Path) -> None:
    """Verify the archive and run Jupyter with the installed package."""
    if not wheel.is_file() or sha256(wheel) != receipt['wheels'].get(wheel.name):
        raise ValueError(f'The release has no verified wheel {wheel.name}')
    recorded = {
        'mode': receipt['mode'],
        'version': receipt['version'],
        'commit': receipt['commit'],
        'wheels': receipt['wheels'],
        'wheel': wheel.name,
        'lesson_commit': checkout(),
    }
    if 'installer' in receipt:
        recorded['installer'] = receipt['installer']
    proof = work / 'wheel.json'
    proof.write_text(json.dumps(recorded), encoding='utf-8')
    env = {key: value for key, value in os.environ.items() if key not in SOURCE_SETTINGS}
    kernel = work / 'kernel'
    subprocess.run([sys.executable, '-m', 'venv', kernel], env=env, check=True, cwd=work)
    python = kernel / 'bin/python'
    install(python, wheel, env, work)
    subprocess.run(
        [python, ROOT / 'website/run_notebooks.py', '--lessons', '--wheel-receipt', proof],
        env=env,
        check=True,
        cwd=work,
    )


def main() -> None:
    """Select a staged candidate or public wheel and qualify the lesson notebooks."""
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--installer-run', type=int, help='successful versioned dev installer run')
    source.add_argument('--staged', type=Path)
    source.add_argument('--delivery', type=Path, help="this run's downloaded Linux delivery")
    source.add_argument('--published', type=Path)
    parser.add_argument(
        '--reuse',
        action='store_true',
        help="with --published: take the publish run's lessons when they ran on the same wheel",
    )
    args = parser.parse_args()
    if args.installer_run is not None and args.installer_run < 1:
        parser.error('--installer-run requires a positive run ID')
    with tempfile.TemporaryDirectory(prefix='edi-notebook-wheel-') as scratch:
        work = Path(scratch)
        if args.installer_run is not None:
            receipt, wheel = installer_wheel(args.installer_run, work)
        elif args.staged:
            receipt, wheel = staged(args.staged)
        elif args.delivery:
            receipt, wheel = delivery_wheel(args.delivery, work)
        else:
            receipt, wheel = published(args.published, work)
            if args.reuse:
                run = publish_lessons(work)
                why = reuse(receipt, work / 'publish-lessons', run) if run else 'no publish run'
                if not why:
                    print(f'Lesson notebooks: the run of publish run {run} on the same wheel')
                    return
                print(f'Lesson notebooks: running them, the publish run is not reused: {why}')
        install_and_run(receipt, wheel, work)


if __name__ == '__main__':
    main()
