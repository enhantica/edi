"""Join unsplit analyzer logs with their archived compile databases."""

import argparse
import hashlib
import json
import posixpath
import re
import shlex
from pathlib import Path

CALLS = {
    'clang-tidy': {'app': 'build/app', 'bindings': 'build/ci'},
    'cppcheck': {'core': 'build/app', 'qt': 'build/app', 'bindings': 'build/ci/cppcheck'},
}


def archive_units(archive, root, tool, call, database):
    path = archive / 'databases' / database
    entries = json.loads((path / 'compile_commands.json').read_text())
    log = (archive / f'{tool}-{call}.log').read_text()
    if tool == 'clang-tidy':
        commands = [
            shlex.split(line)
            for line in re.findall(r'^\[\s*\d+/\d+\]\[[^]]+\] (.+)$', log, re.MULTILINE)
        ]
        observed = {command[-1] for command in commands}
    else:
        observed = set(re.findall(r'^Checking (\S+) \.\.\.$', log, re.MULTILINE))
    observed = {posixpath.normpath(posixpath.join(root, name)) for name in observed}
    matched = set()
    for entry in entries:
        name = posixpath.normpath(posixpath.join(entry['directory'], entry['file']))
        if name in observed:
            matched.add(name)
            relative = Path(name).relative_to(root).as_posix()
            command = entry['command'].replace(root, '.')
            digest = hashlib.sha256(command.encode()).hexdigest()
            yield f'{tool} {call} {database} {relative} {digest}'
    if not observed or observed != matched:
        raise ValueError(
            f'{tool} {call}: missing observations or database entries {observed - matched}'
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--run', required=True)
    parser.add_argument(
        '--retain', type=Path, help='Earlier unsplit record whose coverage must survive'
    )

    args = parser.parse_args()
    lines = [f'# Unsplit analyzer capture from edi CI run {args.run}.']
    for tool, calls in CALLS.items():
        root, commit, version = (args.archive / f'capture-{tool}.txt').read_text().splitlines()
        root = root.removeprefix('root ')
        lines.append(f'# {commit} | {version.strip()}')
        # The outer arguments come from the archived invocation record. Coverage comes from stdout.
        arguments = [
            line
            for line in (args.archive / f'{tool}.txt').read_text().splitlines()
            if line.startswith(f'args {tool} ')
        ]
        if {tuple(line.split()[2:4]) for line in arguments} != set(calls.items()):
            raise ValueError(f'{tool}: incomplete invocation record')
        lines.extend(sorted(arguments))
        for call, database in calls.items():
            lines.extend(sorted(set(archive_units(args.archive, root, tool, call, database))))
    if args.retain:
        prior = args.retain.read_text(encoding='utf-8').splitlines()
        old_arguments = {line for line in prior if line.startswith('args ')}
        new_arguments = {line for line in lines if line.startswith('args ')}
        if old_arguments != new_arguments:
            raise ValueError('analyzer arguments changed since the earlier unsplit run')
        old_units = {line.rsplit(' ', 1)[0] for line in prior if line.startswith(tuple(CALLS))}
        new_units = {line.rsplit(' ', 1)[0] for line in lines if line.startswith(tuple(CALLS))}
        if missing := old_units - new_units:
            raise ValueError(f'the new unsplit run omitted prior units: {sorted(missing)}')
        lines.insert(1, f'# Preserves coverage from {prior[0].removeprefix("# ")}')
    args.output.write_text('\n'.join(lines) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
