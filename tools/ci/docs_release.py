# SPDX-License-Identifier: BSD-3-Clause
"""Check that the public documentation comes from the current stable release."""

import argparse
import json
import os
import subprocess
import time
from pathlib import Path
from urllib.request import urlopen

PUBLIC_VERSION = 'https://easydiffraction.org/docs-version.json'
PUBLIC_REPOSITORY = 'enhantica/edi'


def release_version(tag: str, commit: str) -> dict[str, str]:
    return {'version': tag.removeprefix('v'), 'tag': tag, 'commit': commit}


def expected() -> dict[str, str]:
    """The tag and checked-out commit pinned by the workflow event."""
    tag = os.environ['EDI_DOCS_TAG']
    commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
    if commit != os.environ['GITHUB_SHA']:
        raise SystemExit('Documentation checkout differs from the workflow commit')
    return release_version(tag, commit)


def latest_stable_tag(repo: str) -> str:
    release = json.loads(subprocess.check_output(['gh', 'api', f'repos/{repo}/releases/latest']))
    tag = release['tag_name']
    if not tag.startswith('v') or release['draft'] or release['prerelease']:
        raise SystemExit(f'{tag} is not a published stable release')
    return tag


def latest(wanted: dict[str, str]) -> None:
    """A rerun of an older release must not replace the current stable docs."""
    repo = os.environ['GITHUB_REPOSITORY']
    if latest_stable_tag(repo) != wanted['tag']:
        raise SystemExit(f'{wanted["tag"]} is not the latest published stable release')
    comparison = f'repos/{repo}/compare/{wanted["commit"]}...{wanted["tag"]}'
    info = json.loads(subprocess.check_output(['gh', 'api', comparison]))
    if info['status'] != 'identical':
        raise SystemExit(f'{wanted["tag"]} differs from the documentation checkout')


def check(actual: object, wanted: dict[str, str]) -> None:
    if actual != wanted:
        raise ValueError(f'Expected documentation for {wanted["tag"]} at {wanted["commit"]}')


def check_public_version(wanted: dict[str, str]) -> None:
    url = f'{PUBLIC_VERSION}?check={time.time_ns()}'
    with urlopen(url, timeout=10) as response:  # noqa: S310 - fixed HTTPS origin
        check(json.load(response), wanted)
    print(f'Public documentation verified at {wanted["tag"]} ({wanted["commit"]})')


def audit() -> None:
    """Compare the live site with the latest stable release independently of CI."""
    tag = latest_stable_tag(PUBLIC_REPOSITORY)
    commit_info = json.loads(
        subprocess.check_output(['gh', 'api', f'repos/{PUBLIC_REPOSITORY}/commits/{tag}'])
    )
    try:
        check_public_version(release_version(tag, commit_info['sha']))
    except (OSError, ValueError) as error:
        raise SystemExit(f'Cannot verify the public docs for {tag}: {error}') from None


def live(wanted: dict[str, str]) -> None:
    """Allow time for the hosting webhook and bypass the previous cached response."""
    for attempt in range(30):
        try:
            check_public_version(wanted)
        except (OSError, ValueError):
            if attempt == 29:
                raise SystemExit(f'The public docs did not serve {wanted["tag"]}') from None
            time.sleep(10)
        else:
            return


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('latest', 'stamp', 'check', 'live', 'audit'))
    parser.add_argument('path', type=Path, nargs='?')
    args = parser.parse_args()
    if args.command == 'audit':
        audit()
        return
    wanted = expected()
    if args.command == 'latest':
        latest(wanted)
    elif args.command == 'stamp':
        (args.path / 'docs-version.json').write_text(json.dumps(wanted) + '\n', encoding='utf-8')
    elif args.command == 'check':
        check(json.loads(args.path.read_bytes()), wanted)
    else:
        live(wanted)


if __name__ == '__main__':
    main()
