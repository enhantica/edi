# SPDX-License-Identifier: BSD-3-Clause
"""Recover qualified desktop components for Pages publication."""

import argparse
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

from promote import (
    APP_COMPONENT,
    MAINTENANCE_COMPONENT,
    MAINTENANCE_PLATFORMS,
    PLATFORMS,
    ROOT,
    api,
    component_names,
    digest,
    extract,
    installer_name,
    validate_repository,
)

# A repository recovered for edi-sites is pushed there, and GitHub refuses a file over 100 MiB.
# A test build's archives are release assets of edi-test-builds, with a release's limit (ADR-0071).
PUSHED_ARCHIVE_LIMIT = 95_000_000


def qualified_run(
    repo: str, branch: str, run_id: int, *, require_assessment: bool = False
) -> tuple[dict, list[dict], int]:
    """A completed installer run on this branch, its artifacts and its complete attempt."""
    run = api(repo, f'actions/runs/{run_id}')
    if (
        run['path'] != '.github/workflows/installers.yml'
        or run['status'] != 'completed'
        or run['head_branch'] != branch
        or run['head_repository']['full_name'] != repo
    ):
        raise ValueError('Preview requires a completed desktop installer run on this branch')
    artifacts = api(repo, f'actions/runs/{run_id}/artifacts?per_page=100')['artifacts']
    attempt = qualified_attempt(
        repo, run_id, run['run_attempt'], artifacts, require_assessment=require_assessment
    )
    return run, artifacts, attempt


def deliveries(repo: str, branch: str, run_id: int, output: Path) -> None:
    """Recover the qualified installer deliveries of one attempt for the prerelease draft.

    Each lands in ``installer-<platform>-<attempt>`` as the draft job downloads them, and the
    run's source commit in ``commit``; preview_draft.py validates the deliveries against it.
    """
    run, artifacts, attempt = qualified_run(repo, branch, run_id)
    (output / '.scratch').mkdir(parents=True)
    for platform in PLATFORMS:
        name = f'installer-{platform}-{attempt}'
        shutil.move(recover_artifact(repo, artifacts, name, output / '.scratch'), output / name)
    (output / '.scratch').rmdir()
    (output / 'commit').write_text(run['head_sha'] + '\n')
    print(f'Qualified installers from {run["head_sha"]}, attempt {attempt}')


def stage(repo: str, branch: str, run_id: int, output: Path, *, publication: bool = False) -> None:
    """Recover the repositories and, for publication, all deliveries from the same attempt."""
    run, artifacts, attempt = qualified_run(repo, branch, run_id, require_assessment=publication)
    history = None
    output.mkdir(parents=True)
    if publication:
        (output / 'deliveries').mkdir()
    with tempfile.TemporaryDirectory(prefix='edi-installer-preview-') as temporary:
        scratch = Path(temporary)
        for platform in PLATFORMS:
            delivery_name = f'installer-{platform}-{attempt}'
            delivery = recover_artifact(repo, artifacts, delivery_name, scratch)
            components = recover_artifact(
                repo, artifacts, f'installer-components-{platform}-{attempt}', scratch
            )
            recorded = delivery / 'preview-history.json'
            if not recorded.is_file():
                raise ValueError('Only a calendar preview can be recovered for publication')
            payload = recorded.read_bytes()
            if history is not None and payload != history:
                raise ValueError('Preview release histories differ')
            history = payload
            record = json.loads(payload)
            (release,) = record['releases']
            if record['sequence'] != 'calendar' or release['commit'] != run['head_sha']:
                raise ValueError('Preview history differs from the qualified source')
            version = release['version']
            copy_preview(
                delivery,
                components,
                output,
                PLATFORMS[platform],
                version,
                run['head_sha'],
                save_installer=not publication,
            )
            if publication:
                shutil.move(delivery, output / 'deliveries' / delivery_name)
    if publication:
        (output / 'deliveries/commit').write_text(run['head_sha'] + '\n', encoding='utf-8')
    else:
        (output / 'components/testing/feed.json').write_bytes(history)
    print(f'Qualified preview {version} from {run["head_sha"]}, attempt {attempt}')


def qualified_attempt(
    repo: str, run_id: int, latest: int, artifacts: list[dict], *, require_assessment: bool = False
) -> int:
    """The newest attempt that built and kept every platform itself.

    A rerun of only the draft job makes a later attempt with no installers, so the last attempt
    is not necessarily the qualified one; platforms are never combined across attempts.
    """
    retained = {item['name'] for item in artifacts if not item['expired']}
    for attempt in range(latest, 0, -1):
        jobs = api(repo, f'actions/runs/{run_id}/attempts/{attempt}/jobs?per_page=100')['jobs']
        built = all(
            [job['conclusion'] for job in jobs if job['name'] == f'installer · {platform}']
            == ['success']
            and {f'installer-{platform}-{attempt}', f'installer-components-{platform}-{attempt}'}
            <= retained
            for platform in PLATFORMS
        )
        if built:
            proof = [
                job['conclusion']
                for job in jobs
                if job['name'] == 'Assess the qualified macOS test build'
            ]
            if require_assessment and proof != ['success']:
                raise ValueError(f'Installer attempt {attempt} did not pass Gatekeeper assessment')
            return attempt
    raise ValueError('No attempt of this run built and kept every platform')


def recover_artifact(repo: str, artifacts: list[dict], name: str, scratch: Path) -> Path:
    matches = [item['id'] for item in artifacts if item['name'] == name and not item['expired']]
    if len(matches) != 1:
        raise ValueError(f'Missing or ambiguous preview artifact: {name}')
    archive = scratch / (name + '.zip')
    with archive.open('wb') as stream:
        subprocess.run(
            ['gh', 'api', f'repos/{repo}/actions/artifacts/{matches[0]}/zip'],
            stdout=stream,
            check=True,
        )
    folder = scratch / name
    extract(archive, folder)
    archive.unlink()
    return folder


def copy_preview(
    delivery: Path,
    components: Path,
    output: Path,
    platform: str,
    version: str,
    commit: str,
    *,
    save_installer: bool = True,
) -> None:
    policy = json.loads((ROOT / 'data/distribution.json').read_text())
    name = installer_name(version, platform, 'online')
    url = policy['primary_base'] + policy['repository_paths']['testing'].format(platform=platform)
    metadata = json.loads((delivery / 'installer.json').read_text())
    build = json.loads((delivery / 'build-inputs.json').read_text())
    qualification = json.loads((delivery / 'qualification.json').read_text())
    expected = {
        'download': name,
        'version': version,
        'platform': platform,
        'kind': 'online',
        'edi_commit': commit,
        'repository_url': url,
    }
    if (
        any(metadata.get(key) != value for key, value in expected.items())
        or build['edi_commit'] != commit
        or qualification.get('passed') is not True
        or qualification.get('smoke', {}).get('passed') is not True
        or digest(delivery / name) != metadata['download_sha256']
    ):
        raise ValueError(f'Preview delivery identity or qualification differs: {platform}')
    repository = components / 'testing' / platform
    packages = frozenset(item.name for item in repository.iterdir() if item.is_dir())
    # The app alone, or every component a testing repository holds (voice input withheld).
    allowed = [{APP_COMPONENT}, set(component_names(platform, 'testing'))]
    if platform in MAINTENANCE_PLATFORMS:
        allowed = [names | {MAINTENANCE_COMPONENT} for names in allowed]
    if packages not in allowed:
        raise ValueError(f'Unknown preview component set: {platform}')
    # Only a repository that is pushed also saves its installer.
    limit = PUSHED_ARCHIVE_LIMIT if save_installer else None
    validate_repository(repository, version, expected=packages, limit=limit)
    shutil.copytree(repository, output / 'components' / 'testing' / platform)
    if save_installer:
        (output / 'assets').mkdir(exist_ok=True)
        shutil.copy2(delivery / name, output / 'assets' / name)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', required=True)
    parser.add_argument('--branch', required=True)
    parser.add_argument('--run', type=int, required=True)
    parser.add_argument('--output', type=Path, required=True)
    route = parser.add_mutually_exclusive_group()
    route.add_argument(
        '--deliveries', action='store_true', help='recover only the installer deliveries'
    )
    route.add_argument('--publication', action='store_true', help='recover an assessed test build')
    args = parser.parse_args()
    if args.deliveries:
        deliveries(args.repo, args.branch, args.run, args.output)
    else:
        stage(args.repo, args.branch, args.run, args.output, publication=args.publication)


if __name__ == '__main__':
    main()
