# SPDX-License-Identifier: BSD-3-Clause
"""Transfer a qualified Linux App build for an incremental focused replay."""

import argparse
import json
import os
import posixpath
import re
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path, PurePosixPath

# The workflow retains the replay drivers while it switches to the producer checkout.
sys.path.append(str(Path.cwd() / 'tools/ci'))

from app_test_artifact import APP_HOST, ROOT, check_app_source, identity
from edi_native import git, sha256
from focused_replay import age_inputs, restore_ninja_times

BUILD = Path('build/app')
PAYLOAD = 'payload.tar'
MANIFEST = 'manifest.json'
REQUIRED = {
    APP_HOST,
    'build/app/.edi-app-build-key',
    'build/app/.ninja_deps',
    'build/app/.ninja_log',
    'build/app/build.ninja',
}
EXCLUDED = {'.git', '.git-credentials', '.netrc', '.npmrc', '.ssh'}


def inside(path: PurePosixPath) -> bool:
    """The snapshot contains App build files only."""
    return (
        path.is_relative_to(BUILD.as_posix())
        and '..' not in path.parts
        and not EXCLUDED.intersection(path.parts)
    )


def keep(member: tarfile.TarInfo) -> tarfile.TarInfo | None:
    """Prune credentials and refuse files or links outside the App build."""
    path = PurePosixPath(member.name)
    if EXCLUDED.intersection(path.parts):
        return None
    if path.as_posix() != member.name or not inside(path):
        raise ValueError(f'path outside App snapshot: {member.name}')
    if member.issym() or member.islnk():
        base = path.parent.as_posix() if member.issym() else ''
        target = PurePosixPath(posixpath.normpath(posixpath.join(base, member.linkname)))
        if not inside(target):
            raise ValueError(f'link outside App snapshot: {member.name}')
    elif not (member.isfile() or member.isdir()):
        raise ValueError(f'unsupported App snapshot entry: {member.name}')
    return member


def members_of(archive: tarfile.TarFile) -> list[tarfile.TarInfo]:
    """Check all archive paths before extracting a single file."""
    members = archive.getmembers()
    files = {member.name for member in members if member.isfile()}
    if not files >= REQUIRED or len(members) != len({member.name for member in members}):
        raise ValueError('App snapshot is missing required build files or has repeated paths')
    links = {PurePosixPath(member.name) for member in members if member.issym() or member.islnk()}
    for member in members:
        if keep(member) is None or any(
            parent in links for parent in PurePosixPath(member.name).parents
        ):
            raise ValueError(f'App snapshot has an excluded path: {member.name}')
    return members


def prove() -> None:
    """Require the App executable to carry this checkout's clean source identity."""
    host = ROOT / APP_HOST
    if host.is_symlink() or not host.is_file() or not os.access(host, os.X_OK):
        raise ValueError('App executable is missing')
    check_app_source(host.read_bytes(), git('rev-parse', 'HEAD'))


def check_build_key(tree: Path) -> None:
    """Require the completed App configuration's build key."""
    marker = tree / '.edi-app-build-key'
    if not re.fullmatch(r'[0-9a-f]{64}', marker.read_text(encoding='ascii').strip()):
        raise ValueError('App snapshot has no valid build configuration key')


def record(run: str, attempt: str) -> dict:
    """Observe the checkout, locked environment and compatible SDK for this transfer."""
    if sys.platform != 'linux':
        raise ValueError('App replay snapshots use the Linux App build')
    return identity(run, attempt) | {'kind': 'app-build'}


def pack(out: Path, run: str, attempt: str) -> None:
    """Pack a completed App build and bind it to the producer."""
    if (run, attempt) != (os.environ['GITHUB_RUN_ID'], os.environ['GITHUB_RUN_ATTEMPT']):
        raise ValueError('App snapshot must be packed by its producer')
    observed = record(run, attempt)
    prove()
    tree = ROOT / BUILD
    if tree.is_symlink() or not all((ROOT / path).is_file() for path in REQUIRED):
        raise ValueError('App snapshot needs a completed Ninja build')
    check_build_key(tree)
    if (ROOT / 'build').is_symlink() or out.resolve().is_relative_to(tree):
        raise ValueError('App snapshot needs a separate output directory')
    out.mkdir(parents=True, exist_ok=True)
    payload = out / PAYLOAD
    with tarfile.open(payload, 'w', format=tarfile.PAX_FORMAT) as archive:
        archive.add(tree, arcname=BUILD.as_posix(), filter=keep)
    (out / MANIFEST).write_text(
        json.dumps(observed | {'digest': sha256(payload)}, indent=2) + '\n', encoding='utf-8'
    )
    print(f'App snapshot: packed {observed["source"]} from {run}/{attempt}')


def restore(folder: Path, run: str, attempt: str) -> None:
    """Restore a verified producer build before switching to the requested head."""
    payload = folder / PAYLOAD
    observed = record(run, attempt)
    if json.loads((folder / MANIFEST).read_text(encoding='utf-8')) != (
        observed | {'digest': sha256(payload)}
    ):
        raise ValueError('App snapshot differs from the producer checkout, SDK or runtime')
    if git('status', '--porcelain', '--untracked-files=no'):
        raise ValueError('App snapshot requires a clean producer checkout')
    tree = ROOT / BUILD
    if tree.exists() or tree.is_symlink() or (ROOT / 'build').is_symlink():
        raise ValueError('App snapshot restore requires a fresh build/app directory')
    with (
        tarfile.open(payload, 'r:') as archive,
        tempfile.TemporaryDirectory(dir=tree.parent, prefix='app-restore-') as staged,
    ):
        members = members_of(archive)
        host = archive.extractfile(APP_HOST)
        if host is None or not archive.getmember(APP_HOST).mode & 0o100:
            raise ValueError('App snapshot has no executable host')
        with host:
            check_app_source(host.read(), observed['source'])
        archive.extractall(staged, members=members, filter='data')
        check_build_key(Path(staged) / BUILD)
        restore_ninja_times(BUILD, payload, root=Path(staged))
        age_inputs()
        (Path(staged) / BUILD).rename(tree)
    print(f'App snapshot: restored {observed["source"]} from {run}/{attempt}')


def execute(args: argparse.Namespace) -> None:
    """Run the requested operation on the current checkout."""
    match args.command:
        case 'pack':
            pack(args.out, args.run, args.attempt)
        case 'restore':
            restore(args.folder, args.run, args.attempt)
        case 'prove':
            prove()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    for name, argument in (('pack', '--out'), ('restore', '--folder')):
        command = commands.add_parser(name)
        command.add_argument(argument, type=Path, required=True)
        command.add_argument('--run', default=os.environ.get('GITHUB_RUN_ID', ''))
        command.add_argument('--attempt', default=os.environ.get('GITHUB_RUN_ATTEMPT', ''))
    commands.add_parser('prove')
    try:
        execute(parser.parse_args())
    except (
        OSError,
        KeyError,
        TypeError,
        ValueError,
        tarfile.TarError,
        subprocess.SubprocessError,
    ) as error:
        raise SystemExit(f'App snapshot: {error}') from error


if __name__ == '__main__':
    main()
