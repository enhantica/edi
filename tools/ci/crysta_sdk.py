# SPDX-License-Identifier: BSD-3-Clause
"""edi's one crysta: the C++ SDK built from the pinned crysta commit (edi ADR-0083).

  crysta_sdk.py fetch --platform P    reuse or unpack the pinned commit's SDK, check it
  crysta_sdk.py check --sdk DIR --platform P    the fingerprint check alone (CRYSTA_SDK_DIR)
  crysta_sdk.py preflight --source-lock PATH --platform P --lockfile PATH --environment ENV
      compare producer and consumer ABI package locks before compiling a cold SDK
  crysta_sdk.py pins pixi.toml    the pinned commit
  crysta_sdk.py surface --source CHECKOUT --commit SHA ARCHIVE...
      put the generated record of the public Python names into a packed SDK, for the tracked one
  crysta_sdk.py pack --prefix DIR --sha SHA --tree TREE --platform P --key KEY --archives DIR
      pack an installed crysta compiled for the browser or with ThreadSanitizer (crysta-compile.sh)

`fetch --key KEY` of those two refuses an archive made with another toolchain or other options.

The pin is `CRYSTA_COMMIT` under `[activation.env]` in pixi.toml. The public crysta repository
publishes that commit's SDK once per platform (ADR-0148), and every run hands it to its jobs as an
archive in `CRYSTA_SDK_ARCHIVES` (default build/crysta-sdk-archives); a desk build packs it from a
crysta checkout (crysta: `pixi run -e cpp-ci sdk-pack <sha> <platform> <dir>`) or points
CRYSTA_SDK_DIR at one. Every refusal exits 1 naming its cause.
"""

from __future__ import annotations

import argparse
import contextlib
import gzip
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tomllib
from collections.abc import Iterator
from pathlib import Path
from typing import NoReturn

ROOT = Path(__file__).resolve().parents[2]
NATIVE = ('linux-64', 'osx-arm64', 'win-64')
# The same commit for the browser and with ThreadSanitizer, without tests of their own.
COMPILED = ('wasm32', 'linux-64-tsan')
PLATFORMS = (*NATIVE, *COMPILED)
MANIFEST = 'share/crysta-sdk/manifest.json'
TRACKED_SURFACE = 'data/python-surface.json'
SURFACE = 'share/crysta/python-surface.json'


class RefusedError(Exception):
    """A precondition failed: edi builds against no crysta."""


def refuse(message: str) -> NoReturn:
    """Stop with ``message`` as the refusal."""
    raise RefusedError(message)


# THE pin reader (edi ADR-0083): every reader of the crysta commit goes through it.
def pinned(text: str | None = None) -> str:
    """The crysta commit pixi.toml pins, from its `[activation.env]` table."""
    text = text if text is not None else (ROOT / 'pixi.toml').read_text(encoding='utf-8')
    sha = tomllib.loads(text).get('activation', {}).get('env', {}).get('CRYSTA_COMMIT', '')
    if not re.fullmatch(r'[0-9a-f]{40}', sha):
        refuse(f'pixi.toml pins no crysta commit (CRYSTA_COMMIT {sha!r} under [activation.env])')
    return sha


def archive_name(sha: str, platform: str) -> str:
    return f'crysta-sdk-{sha}-{platform}.tar.gz'


def sha256(path: Path) -> str:
    """Return the hex sha256 of the file at ``path``."""
    digest = hashlib.sha256()
    with path.open('rb') as fh:
        for block in iter(lambda: fh.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def lock_packages(
    env: str, platform: str, lockfile: Path | None = None
) -> dict[str, tuple[str, str]]:
    """Return ``{name: (version, build)}`` pixi.lock resolves for ``env`` on ``platform``."""
    lines = (lockfile or ROOT / 'pixi.lock').read_text(encoding='utf-8').splitlines()
    environments_at = next((i for i, line in enumerate(lines) if line == 'environments:'), None)
    if environments_at is None:
        refuse(f'{lockfile or ROOT / "pixi.lock"}: missing lock environments')
    head = lines[:environments_at]
    plats: dict[str, str] = {}  # lock platform name -> conda subdir (without `subdir:`, its name)
    name = None
    for ln in head:
        if m := re.match(r'^- name: (\S+)$', ln):
            name = plats[m.group(1)] = m.group(1)
        elif (m := re.match(r'^  subdir: (\S+)$', ln)) and name:
            plats[name] = m.group(1)
    keys = {n for n, s in plats.items() if s == platform} | {platform}  # a key named as its subdir
    found, in_env, in_key = {}, False, False
    for ln in lines:
        if re.match(r'^  \S', ln):
            in_env = ln.strip() == f'{env}:'
        elif in_env and re.match(r'^      \S+:$', ln):
            in_key = ln.strip()[:-1] in keys
        elif (
            in_env
            and in_key
            and (m := re.match(r'^      - conda: \S+/([^/]+?)\.(?:conda|tar\.bz2)$', ln))
        ):
            pkg, version, build = m.group(1).rsplit('-', 2)
            found[pkg] = (version, build)
        elif ln.startswith('packages:'):
            break
    return found or refuse(f'pixi.lock resolves nothing for environment {env!r} on {platform}')


# I25: the ABI packages edi itself requires an SDK to declare — never the SDK's own list.
REQUIRED = {
    'linux-64': {
        'gcc_impl_linux-64',
        'gxx_impl_linux-64',
        'libgcc',
        'libgcc-devel_linux-64',
        'libstdcxx',
        'libstdcxx-devel_linux-64',
        'libgomp',
        'sysroot_linux-64',
        'eigen',
        'sleef',
    },
    'osx-arm64': {
        'clang_impl_osx-arm64',
        'clangxx_impl_osx-arm64',
        'libcxx',
        'libcxx-devel',
        'llvm-openmp',
        'eigen',
        'sleef',
    },
}
REQUIRED['win-64'] = {'vs2022_win-64', 'vc14_runtime', 'vcomp14', 'eigen'}
TESTED = ('lib/libcrysta_core.a', 'bin/crysta')  # the qualified bytes the manifest's hashes bind
RUNTIME = 'lib/crysta-runtime'  # The env libraries the SDK's CLI carries


def preflight(source_lock: Path, platform: str, lockfile: Path, environment: str) -> None:
    """Refuse incompatible locked ABI packages before an uncached SDK is compiled."""
    producer = lock_packages('cpp-ci', platform, source_lock)
    consumer = lock_packages(environment, platform, lockfile)
    differences = []
    for name in sorted(REQUIRED[platform]):
        built, used = producer.get(name), consumer.get(name)
        if built is None or used is None or built != used:
            differences.append(f'{name}: producer {built!r}, consumer {used!r}')
    if differences:
        refuse(
            f'SDK package locks differ for {platform}, environment {environment!r}: '
            + '; '.join(differences)
        )


def tested_paths(platform: str) -> tuple[str, str]:
    """The actual qualified library and CLI layout for the target."""
    return ('lib/crysta_core.lib', 'bin/crysta.exe') if platform == 'win-64' else TESTED


def runtime_paths(sdk_dir: Path, platform: str) -> set[str]:
    """Every runtime file carried by the SDK."""
    if platform == 'win-64':
        return {
            p.relative_to(sdk_dir).as_posix()
            for p in (sdk_dir / 'bin').iterdir()
            if p.suffix.lower() == '.dll'
        }
    return {p.relative_to(sdk_dir).as_posix() for p in (sdk_dir / RUNTIME).glob('*')}


@contextlib.contextmanager
def acquisition_lock(path: Path) -> Iterator[None]:
    """Serialize acquisitions using the native file lock on either host."""
    with path.open('a+b') as lock:
        if os.name == 'nt':
            import msvcrt  # noqa: PLC0415 - Windows-only standard library

            if lock.seek(0, os.SEEK_END) == 0:
                lock.write(b'0')
                lock.flush()
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_LOCK, 1)
            try:
                yield
            finally:
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl  # noqa: PLC0415 - Unix-only standard library

            fcntl.flock(lock, fcntl.LOCK_EX)
            yield


def untested_allowed() -> bool:
    """Whether this local build may use an SDK packed without its tests; never in CI."""
    allowed = os.environ.get('EDI_ALLOW_UNTESTED_SDK', '')
    if allowed not in {'', '1'}:
        refuse(f'EDI_ALLOW_UNTESTED_SDK is {allowed!r}: it is 1 or unset')
    if allowed and (os.environ.get('CI') or os.environ.get('GITHUB_ACTIONS')):
        refuse('EDI_ALLOW_UNTESTED_SDK=1 is for a local trial: CI never builds on an untested SDK')
    return allowed == '1'


def qualified(sdk_dir: Path, tested: dict) -> None:
    """Refuse a tier that missed a case, and an untested one without the local switch."""
    allow_untested = untested_allowed()
    for tier in ('cpp_tier', 'corpus'):
        t = tested.get(tier) or {}
        # An SDK packed for a local trial without its tests says so, whatever counts sit beside the
        # marker; only that trial may use it.
        if 'untested' in t:
            if t['untested'] is not True:
                refuse(f'{sdk_dir}: the {tier} untested marker is malformed ({t})')
            if not allow_untested:
                refuse(
                    f'{sdk_dir}: the {tier} qualification never ran (an untested SDK); '
                    'EDI_ALLOW_UNTESTED_SDK=1 lets a local build use it'
                )
            continue
        if not (
            type(t.get('total')) is int
            and type(t.get('passed')) is int
            and t['total'] > 0
            and t['passed'] == t['total']
        ):
            refuse(f'{sdk_dir}: the {tier} qualification is not complete ({t})')


def windows_shape(sdk_dir: Path, manifest: dict, carried: dict) -> None:
    """Validate the case-insensitive DLL namespace and configured MSVC ABI."""
    if len({p.lower() for p in carried}) != len(carried):
        refuse(f'{sdk_dir}: Windows runtime names have case aliases')
    for rel in carried:
        if not re.fullmatch(r'bin/[A-Za-z0-9_.-]+\.dll', rel, re.IGNORECASE):
            refuse(f'{sdk_dir}: unsafe Windows runtime name {rel!r}')

    compiler = manifest['fingerprint'].get('compiler', {})
    profile_error = f'{sdk_dir}: Windows SDK lacks its qualified MSVC DLL runtime/compiler'
    if (
        not carried
        or not isinstance(compiler, dict)
        or not isinstance(compiler.get('version'), str)
    ):
        refuse(profile_error)
    if (
        compiler.get('id') != 'MSVC'
        or compiler.get('architecture') != 'x64'
        or compiler.get('runtime') != 'MultiThreadedDLL'
        or not re.fullmatch(r'19\.[0-9]+\.[0-9]+(?:\.[0-9]+)?', compiler['version'])
    ):
        refuse(profile_error)


def shape(sdk_dir: Path, manifest: dict, platform: str) -> None:
    """F15: schema, clean identity, edi's required fingerprint set, the qualified binaries."""
    sha, tree = manifest.get('source_sha', ''), manifest.get('source_tree', '')
    hexes = all(re.fullmatch(r'[0-9a-f]{40}', v) for v in (sha, tree))
    if manifest.get('schema') != 1 or not hexes:
        refuse(f'{sdk_dir}: manifest schema/source identity is malformed')
    if manifest.get('identity') != f'git:{sha}':
        refuse(f'{sdk_dir}: identity {manifest.get("identity")!r} is not the clean git:{sha}')
    names = sorted(p.get('name') for p in manifest.get('fingerprint', {}).get('packages', []))
    if names != sorted(REQUIRED[platform]):
        refuse(f'{sdk_dir}: fingerprint {names} is not the required {sorted(REQUIRED[platform])}')
    tested = manifest.get('tested') or {}
    qualified(sdk_dir, tested)
    # Absent bytes and an absent record never qualify each other
    for rel in tested_paths(platform):
        want = (tested.get('sha256') or {}).get(rel)
        if not (isinstance(want, str) and re.fullmatch(r'[0-9a-f]{64}', want)):
            refuse(f'{sdk_dir}: the manifest records no sha256 for the tested {rel}')
        if not (sdk_dir / rel).is_file() or sha256(sdk_dir / rel) != want:
            refuse(f'{sdk_dir}: {rel} is missing or not the qualified binary the manifest records')
    # The runtime the CLI loads is the qualified one, nothing else beside it
    hashes = tested.get('sha256') or {}
    carried = (
        {k: v for k, v in hashes.items() if (k.startswith('bin/') and k.lower().endswith('.dll'))}
        if platform == 'win-64'
        else {k: v for k, v in hashes.items() if k.startswith(RUNTIME + '/')}
    )
    present = runtime_paths(sdk_dir, platform)
    if platform == 'win-64':
        windows_shape(sdk_dir, manifest, carried)
    if present != set(carried):
        refuse(f'{sdk_dir}: runtime holds {sorted(present)}, not the qualified {sorted(carried)}')
    for rel, want in carried.items():
        if sha256(sdk_dir / rel) != want:
            refuse(f'{sdk_dir}: {rel} is not the qualified runtime the manifest records')


def compatible(sdk: dict, got: tuple[str, str] | None) -> bool:
    """I25: a fingerprint package must resolve identically in the consuming environment."""
    return got == (sdk['version'], sdk['build'])


def macos_target(value: object) -> tuple[int, int, int] | None:
    """A declared numeric deployment target, normalized for version ordering."""
    if not isinstance(value, str) or not re.fullmatch(r'[0-9]+(?:\.[0-9]+){0,2}', value):
        return None
    parts = [int(part) for part in value.split('.')]
    return tuple((parts + [0, 0])[:3])


def check(
    sdk_dir: Path,
    platform: str,
    *,
    lockfile: Path | None = None,
    environment: str | None = None,
    key: str | None = None,
) -> dict:
    """Refuse an SDK built for another platform or toolchain (I25); return its manifest."""
    manifest = json.loads((sdk_dir / MANIFEST).read_text(encoding='utf-8'))
    if manifest.get('platform') != platform:
        refuse(f'{sdk_dir} is a {manifest.get("platform")} SDK, not {platform}')
    if platform in COMPILED:
        if not key or manifest.get('key') != key:
            refuse(f'{sdk_dir} was compiled as {manifest.get("key")!r}, not {key!r}')
        return manifest
    shape(sdk_dir, manifest, platform)
    env = environment or os.environ.get('PIXI_ENVIRONMENT_NAME') or 'default'
    locked = lock_packages(env, platform, lockfile) if lockfile else lock_packages(env, platform)
    bad = [
        f'{p["name"]} {p["version"]} {p["build"]} (locked {locked.get(p["name"])})'
        for p in manifest['fingerprint']['packages']
        if not compatible(p, locked.get(p['name']))
    ]
    target = manifest['fingerprint'].get('macos_deployment_target')
    here = os.environ.get('MACOSX_DEPLOYMENT_TARGET') or None
    if platform == 'osx-arm64':
        sdk_target, consumer_target = macos_target(target), macos_target(here)
        if sdk_target is None or consumer_target is None or sdk_target > consumer_target:
            bad.append(f'deployment target {target} (this environment {here})')
    elif target != here:
        bad.append(f'deployment target {target} (this environment {here})')
    if bad:
        refuse(f'the SDK fingerprint does not resolve in environment {env!r}: {"; ".join(bad)}')
    return manifest


def fetch(platform: str) -> Path:
    """The pinned commit's unpacked SDK: reused when present, else unpacked from its archive."""
    sha = pinned()
    home = ROOT / 'build' / 'crysta-sdk' / f'{sha}-{platform}'
    home.parent.mkdir(parents=True, exist_ok=True)
    # One acquisition at a time into the cache every environment shares
    with acquisition_lock(home.parent / '.lock'):
        marker = home / '.sdk-sha256'
        if marker.is_file() and (home / MANIFEST).is_file():
            kept = json.loads((home / MANIFEST).read_text(encoding='utf-8'))
            if kept.get('source_sha') == sha and kept.get('platform') == platform:
                return home
        archives = Path(
            os.environ.get('CRYSTA_SDK_ARCHIVES') or ROOT / 'build' / 'crysta-sdk-archives'
        )
        tarball = archives / archive_name(sha, platform)
        if not tarball.is_file():
            refuse(
                f'{tarball} is missing: the public crysta repository has it in the release of '
                f'that commit; without one, '
                + (
                    f'compile it (pixi run -e app crysta-compile {platform})'
                    if platform in COMPILED
                    else f'pack it in a crysta checkout at {sha} (pixi run -e cpp-ci sdk-pack '
                    f'{sha} {platform} {archives}) or set CRYSTA_SDK_DIR'
                )
            )
        shutil.rmtree(home, ignore_errors=True)
        home.mkdir(parents=True)
        with tarfile.open(tarball) as tar:
            tar.extractall(home, filter='data')
        manifest = json.loads((home / MANIFEST).read_text(encoding='utf-8'))
        if not isinstance(manifest, dict):
            refuse(f'{tarball}: SDK manifest is not an object; requested {sha} on {platform}')
        if manifest.get('source_sha') != sha or manifest.get('platform') != platform:
            refuse(
                f'{tarball}: SDK source {manifest.get("source_sha")!r} on '
                f'{manifest.get("platform")!r} differs from requested source {sha} on {platform}'
            )
        marker.write_text(sha256(tarball) + '\n', encoding='utf-8')
        return home


def pack(prefix: Path, sha: str, tree: str, platform: str, key: str, archives: Path) -> Path:
    """An installed crysta as an archive like the SDKs', with a manifest that names what it is."""
    if not all(re.fullmatch(r'[0-9a-f]{40}', value) for value in (sha, tree)):
        refuse('the commit or the tree is not a full id')
    manifest = {
        'schema': 1,
        'identity': f'git:{sha}',
        'source_sha': sha,
        'source_tree': tree,
        'platform': platform,
        'key': key,
    }
    target = prefix / MANIFEST
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(manifest, indent=1) + '\n', encoding='utf-8')
    packed = io.BytesIO()
    with tarfile.open(fileobj=packed, mode='w') as made:
        for path in sorted(prefix.rglob('*')):
            entry = made.gettarinfo(path, path.relative_to(prefix).as_posix())
            entry.uid = entry.gid = entry.mtime = 0
            entry.uname = entry.gname = ''
            if entry.isreg():
                with path.open('rb') as content:
                    made.addfile(entry, content)
            else:
                made.addfile(entry)
    archives.mkdir(parents=True, exist_ok=True)
    archive = archives / archive_name(sha, platform)
    archive.write_bytes(gzip.compress(packed.getvalue(), mtime=0))
    checksum = archive.with_name(archive.name + '.sha256')
    checksum.write_text(f'{sha256(archive)}  {archive.name}\n', encoding='ascii', newline='\n')
    return archive


def surface(tracked: bytes) -> bytes:
    """The record of the public Python names the SDK carries, from crysta's tracked one.

    The tracked record also holds review history. edi's superset gate reads three things of it, and
    the SDK carries those alone: the schema, the direction of the constraint and the names with
    their members. The check of what CI stores accepts this form of the listed commit's record and
    no other (stored_source.py).
    """
    record = json.loads(tracked)
    public = {
        name: {'members': list(entry['members'])}
        for name, entry in sorted(record['public'].items())
    }
    names = [*public, *(member for entry in public.values() for member in entry['members'])]
    direction = re.sub(r' \([^()]*\)', '', record['directionality'])
    if type(record['schema']) is not int or not all(re.fullmatch(r'\w+', name) for name in names):
        raise ValueError('the record of the public names has another form')
    made = {'schema': record['schema'], 'directionality': direction, 'public': public}
    return (json.dumps(made, ensure_ascii=False, indent=1) + '\n').encode()


def put_surface(archive: Path, record: bytes) -> None:
    """Write a packed SDK again with this record, the rest as it is, and its checksum."""
    with tarfile.open(archive) as held:
        members = [
            (entry, held.extractfile(entry).read() if entry.isreg() else b'') for entry in held
        ]
    if [entry.name for entry, _ in members].count(SURFACE) != 1:
        raise ValueError('the archive has no one record of the public names')
    packed = io.BytesIO()
    with tarfile.open(fileobj=packed, mode='w') as made:
        for entry, data in members:
            content = record if entry.name == SURFACE else data
            if entry.isreg():
                entry.size = len(content)
            made.addfile(entry, io.BytesIO(content) if entry.isreg() else None)
    archive.write_bytes(gzip.compress(packed.getvalue(), mtime=0))
    checksum = archive.with_name(archive.name + '.sha256')
    checksum.write_text(f'{sha256(archive)}  {archive.name}\n', encoding='ascii', newline='\n')


def receipt(sha: str, platform: str) -> str:
    """The provenance line of this run's SDK archive, for a job that consumes it as it is."""
    archives = Path(
        os.environ.get('CRYSTA_SDK_ARCHIVES') or ROOT / 'build' / 'crysta-sdk-archives'
    )
    tarball = archives / archive_name(sha, platform)
    with tarfile.open(tarball) as tar:
        names = [m for m in tar.getmembers() if m.name.removeprefix('./') == MANIFEST]
        data = tar.extractfile(names[0]) if len(names) == 1 else None
        manifest = json.load(data) if data else {}
    found = (manifest.get('source_sha'), manifest.get('platform')) if manifest else ()
    if found != (sha, platform) or not manifest.get('source_tree'):
        refuse(f'{tarball}: its manifest is not the SDK of {sha} on {platform}')
    return (
        f'crysta: using SDK build-{sha} tree {manifest["source_tree"]} '
        f'sha256 {sha256(tarball)} platform {platform}'
    )


def main(argv: list[str]) -> int:
    """Dispatch a subcommand; a refusal exits 1."""
    parser = argparse.ArgumentParser(prog='crysta_sdk.py', description=__doc__)
    sub = parser.add_subparsers(dest='cmd', required=True)
    fetch_parser = sub.add_parser('fetch')
    fetch_parser.add_argument('--platform', required=True, choices=PLATFORMS)
    pre = sub.add_parser('preflight')
    pre.add_argument('--source-lock', required=True, type=Path)
    pre.add_argument('--platform', required=True, choices=NATIVE)
    pre.add_argument('--lockfile', required=True, type=Path)
    pre.add_argument('--environment', required=True)
    # The pinned commit
    sub.add_parser('pins').add_argument('pixi_toml', type=Path)
    put = sub.add_parser('surface')
    put.add_argument('--source', required=True, type=Path)
    put.add_argument('--commit', required=True)
    put.add_argument('archives', nargs='+', type=Path)
    shown = sub.add_parser('receipt')
    shown.add_argument('--sha', required=True)
    shown.add_argument('--platform', required=True, choices=PLATFORMS)
    p = sub.add_parser('check')
    p.add_argument('--sdk', required=True, type=Path)
    p.add_argument('--platform', required=True, choices=PLATFORMS)
    made = sub.add_parser('pack')
    for name in ('--sha', '--tree', '--key'):
        made.add_argument(name, required=True)
    made.add_argument('--platform', required=True, choices=COMPILED)
    for name in ('--prefix', '--archives'):
        made.add_argument(name, required=True, type=Path)
    for command in (fetch_parser, p):
        command.add_argument('--key')
        command.add_argument('--lockfile', type=Path)
        command.add_argument('--environment')
    a = parser.parse_args(argv)
    try:
        run(a)
    except subprocess.CalledProcessError:
        print(f'crysta_sdk.py {a.cmd}: REFUSED — git gives no record', file=sys.stderr)
        return 1
    except (RefusedError, OSError, KeyError, ValueError, tarfile.TarError) as refusal:
        print(f'crysta_sdk.py {a.cmd}: REFUSED — {refusal}', file=sys.stderr)
        return 1
    return 0


def run(a: argparse.Namespace) -> None:
    """Run one subcommand; `fetch` and `check` print the provenance line the CI evidence reads."""
    if a.cmd == 'receipt':
        print(receipt(a.sha, a.platform))
        return
    if a.cmd == 'pins':
        print(pinned(a.pixi_toml.read_text(encoding='utf-8')))
        return
    if a.cmd == 'pack':
        archive = pack(a.prefix, a.sha, a.tree, a.platform, a.key, a.archives)
        print(f'crysta: packed {archive.name}')
        return
    if a.cmd == 'surface':
        show = ['git', '-C', str(a.source), 'show', f'{a.commit}:{TRACKED_SURFACE}']
        record = surface(subprocess.run(show, check=True, capture_output=True).stdout)
        for archive in a.archives:
            put_surface(archive, record)
        print(f'crysta: {len(a.archives)} SDK archives carry the generated public names')
        return
    if a.cmd == 'preflight':
        preflight(a.source_lock, a.platform, a.lockfile, a.environment)
        print(f'crysta: SDK ABI package locks match {a.platform} / {a.environment}')
        return
    home = fetch(a.platform) if a.cmd == 'fetch' else a.sdk.resolve()
    options = {
        key: getattr(a, key) for key in ('lockfile', 'environment', 'key') if getattr(a, key, None)
    }
    manifest = check(home, a.platform, **options)
    digest = (home / '.sdk-sha256').read_text().strip() if a.cmd == 'fetch' else 'diagnostic'
    print(  # line 1: the provenance line build-crysta.sh prints; line 2: the SDK's directory
        f'crysta: using SDK build-{manifest["source_sha"]} tree {manifest["source_tree"]} '
        f'sha256 {digest} platform {a.platform}'
    )
    print(home)


if __name__ == '__main__':
    raise SystemExit(main(sys.argv[1:]))
