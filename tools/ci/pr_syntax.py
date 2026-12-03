# SPDX-License-Identifier: BSD-3-Clause
"""Check changed translation units with Clang and their configured compile flags."""

import json
import shlex
import subprocess
import sys
from pathlib import Path

from app_inputs import changed


def clang(command: str) -> list[str]:
    compiler, *flags = shlex.split(command)
    args = iter(flags if Path(compiler).name != 'ccache' else flags[1:])
    kept = []
    for flag in args:
        if flag in {'-o', '-MF', '-MT', '-MQ'}:
            next(args)
        elif flag not in {'-c', '-MD', '-MMD', '-MP'}:
            kept.append(flag)
    driver = 'clang' if Path(compiler).name.endswith('cc') else 'clang++'
    return [driver, '-fsyntax-only', '-Wno-unknown-warning-option', *kept]


def main() -> int:
    paths = {Path(path).resolve() for path in changed(sys.argv[1], 'HEAD', no_renames=True)}
    failed = False
    for db in ('build/app/compile_commands.json', 'build/ci/compile_commands.json'):
        for entry in json.loads(Path(db).read_text(encoding='utf-8')):
            if Path(entry['directory'], entry['file']).resolve() in paths:
                failed |= bool(
                    subprocess.run(
                        clang(entry['command']),
                        cwd=entry['directory'],
                        check=False,
                    ).returncode
                )
    return failed


if __name__ == '__main__':
    sys.exit(main())
