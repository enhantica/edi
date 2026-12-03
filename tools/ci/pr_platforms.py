# SPDX-License-Identifier: BSD-3-Clause
"""Select the extra desktop platform for a task pull request."""

import fnmatch
import subprocess
import sys

from app_inputs import changed

MACOS = (
    '.github/actions/ccache/*',
    '.github/actions/crysta-sdk/*',
    '.github/actions/setup-pixi/*',
    '.github/workflows/ci.yml',
    '.github/workflows/crysta-sdk.yml',
    '.github/workflows/installers.yml',
    'app/*mac_*',
    'app/*/mac_*',
    'app/*.mm',
    'app/*.m',
    'app/*Info.plist*',
    'app/*entitlements*',
    'app/*.icns',
    'CMakeLists.txt',
    'cmake/*',
    'app/CMakeLists.txt',
    'pixi.lock',
    'pixi.toml',
    'tools/ci/app-build.sh',
    'tools/ci/app-platform.sh',
    'tools/ci/app_inputs.py',
    'tools/ci/pr_platforms.py',
    'tools/ci/crysta*',
    'tools/installer/*',
)


def macos(paths: list[str]) -> bool:
    return any(fnmatch.fnmatchcase(path, pattern) for path in paths for pattern in MACOS)


def platform_sources(base: str, head: str, paths: list[str]) -> bool:
    """A shared native or QML file can contain a macOS branch."""
    source = [
        path
        for path in paths
        if path.startswith(('app/', 'core/', 'cli/', 'lib/', 'assistant/native/'))
        and path.endswith(('.cpp', '.c', '.hpp', '.h', '.qml'))
    ]
    if not source:
        return False
    result = subprocess.run(
        [
            'git',
            '--literal-pathspecs',
            'grep',
            '-qI',
            '-E',
            r'Q_OS_MAC(OS)?|__APPLE__|[Mm]ac[Oo][Ss]|[Dd]arwin',
            base,
            head,
            '--',
            *source,
        ],
        check=False,
    )
    # A missing ref or unobservable read also takes the broader route.
    return result.returncode != 1


def main() -> None:
    try:
        # Keep both the former and current paths of a rename.
        paths = changed(sys.argv[1], sys.argv[2], no_renames=True)
    except subprocess.CalledProcessError:
        print('PR comparison unavailable; include macOS', file=sys.stderr)
        extra = True
    else:
        extra = macos(paths) or platform_sources(sys.argv[1], sys.argv[2], paths)
        print(f'PR macOS inputs {"changed" if extra else "unchanged"}', file=sys.stderr)
    print(f'macos={str(extra).lower()}')


if __name__ == '__main__':
    main()
