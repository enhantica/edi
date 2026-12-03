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


def expected() -> dict[str, str]:
    """The tag and checked-out commit pinned by the workflow event."""
    tag = os.environ['EDI_DOCS_TAG']
    commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
    if commit != os.environ['GITHUB_SHA']:
        raise SystemExit('Documentation checkout differs from the workflow commit')
    return {'version': tag.removeprefix('v'), 'tag': tag, 'commit': commit}


def latest(wanted: dict[str, str]) -> None:
    """A rerun of an older release must not replace the current stable docs."""
    repo = os.environ['GITHUB_REPOSITORY']
    release = json.loads(subprocess.check_output(['gh', 'api', f'repos/{repo}/releases/latest']))
    if release['tag_name'] != wanted['tag'] or release['draft'] or release['prerelease']:
        raise SystemExit(f'{wanted["tag"]} is not the latest published stable release')
    comparison = f'repos/{repo}/compare/{wanted["commit"]}...{wanted["tag"]}'
    info = json.loads(subprocess.check_output(['gh', 'api', comparison]))
    if info['status'] != 'identical':
        raise SystemExit(f'{wanted["tag"]} differs from the documentation checkout')


def check(actual: object, wanted: dict[str, str]) -> None:
    if actual != wanted:
        raise ValueError(f'Expected documentation for {wanted["tag"]} at {wanted["commit"]}')


def live(wanted: dict[str, str]) -> None:
    """Allow time for the hosting webhook and bypass the previous cached response."""
    for attempt in range(30):
        url = f'{PUBLIC_VERSION}?run={os.environ["GITHUB_RUN_ID"]}&check={time.time_ns()}'
        try:
            with urlopen(url, timeout=10) as response:  # noqa: S310 - fixed HTTPS origin
                check(json.load(response), wanted)
        except (OSError, ValueError):
            if attempt == 29:
                raise SystemExit(f'The public docs did not serve {wanted["tag"]}') from None
            time.sleep(10)
        else:
            print(f'Public documentation verified at {wanted["tag"]} ({wanted["commit"]})')
            return


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('latest', 'stamp', 'check', 'live'))
    parser.add_argument('path', type=Path, nargs='?')
    args = parser.parse_args()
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
