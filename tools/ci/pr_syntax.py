# SPDX-License-Identifier: BSD-3-Clause
"""Check changed translation units with Clang and their configured compile flags."""

import json
import shlex
import subprocess
import sys
from pathlib import Path

from app_inputs import changed


def clang(command: str, driver: str, *, cxx: bool) -> list[str]:
    compiler, *flags = shlex.split(command)
    args = iter(flags if Path(compiler).name != 'ccache' else flags[1:])
    kept = []
    for flag in args:
        if flag in {'-o', '-MF', '-MT', '-MQ'}:
            next(args)
        elif flag not in {'-c', '-MD', '-MMD', '-MP'}:
            kept.append(flag)
    mode = ['--driver-mode=g++'] if cxx else []
    return [driver, *mode, '-fsyntax-only', '-Wno-unknown-warning-option', *kept]


def main() -> int:
    paths = {Path(path).resolve() for path in changed(sys.argv[1], 'HEAD', no_renames=True)}
    drivers = sorted(Path(sys.executable).parent.glob('clang-[0-9]*'))
    if len(drivers) != 1:
        sys.exit('preflight: expected the pinned Clang driver in the cpp-lint environment')
    driver = str(drivers[0])
    failed = False
    for db in ('build/app/compile_commands.json', 'build/ci/compile_commands.json'):
        for entry in json.loads(Path(db).read_text(encoding='utf-8')):
            source = Path(entry['directory'], entry['file']).resolve()
            if source in paths:
                failed |= bool(
                    subprocess.run(
                        clang(entry['command'], driver, cxx=source.suffix != '.c'),
                        cwd=entry['directory'],
                        check=False,
                    ).returncode
                )
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())
