# SPDX-License-Identifier: BSD-3-Clause
"""Independent command and Result requirements for lesson replay."""

from __future__ import annotations

import re
from functools import cache
from pathlib import Path

import yaml

DECLARATIONS = Path(__file__).resolve().parents[2] / 'docs/user/lessons/execution.yml'
STEP_ANCHOR = re.compile(r'<a id="(step-\d+)"></a>')


@cache
def declarations() -> dict:
    return yaml.safe_load(DECLARATIONS.read_text(encoding='utf-8'))


def has_shell(source: str | None) -> bool:
    """Whitespace and comments do not perform a lesson command."""
    if source and not isinstance(source, str):
        raise ValueError('Command line code must be a shell string')
    return any(
        line not in {'', ':', 'true'} and not line.startswith('#')
        for line in map(str.strip, (source or '').splitlines())
    )


def cli_commands(record: dict) -> set[str]:
    """Require the independently declared executable and reading steps before running commands."""
    name = record['id']
    expected = declarations()[name]['cli']
    commands, reading = set(expected['commands']), set(expected.get('reading', []))
    offered = {
        step['id']: step
        for step in record['steps']
        if 'cli' in step.get('interfaces', record['interfaces'])
    }
    if not commands or commands & reading or commands | reading != offered.keys():
        raise ValueError(f'{name}: Command line steps disagree with the execution inventory')
    actual = {anchor for anchor, step in offered.items() if has_shell(step.get('cli') or '')}
    if commands != actual:
        raise ValueError(
            f'{name}: Command line commands missing at {sorted(commands - actual)} '
            f'or added at reading steps {sorted(actual - commands)}'
        )
    saved = expected.get('saved_result')
    if saved is None and 'cli_verify' in record:
        raise ValueError(f'{name}: saved Result check disagrees with the execution inventory')
    checks = expected.get('result', {})
    if saved is not None:
        if (
            checks
            or not has_shell(record.get('cli_verify'))
            or not valid_patterns({'saved': saved}, {'saved'})
        ):
            raise ValueError(f'{name}: saved Result check disagrees with the execution inventory')
    elif not valid_patterns(checks, commands):
        raise ValueError(f'{name}: Command line lesson needs a Result check on an executable step')
    return commands


def valid_patterns(checks: dict, offered: set[str]) -> bool:
    if not isinstance(checks, dict) or not checks or checks.keys() - offered:
        return False
    for patterns in checks.values():
        if not isinstance(patterns, list) or not patterns:
            return False
        for pattern in patterns:
            if not isinstance(pattern, str) or not pattern.strip():
                return False
            try:
                if re.search(pattern, ''):
                    return False
            except re.error:
                return False
    return True


def check_output(name: str, route: str, outputs: dict[str, str]) -> None:
    """Match the stated Result evidence at the step that produces it."""
    checks = declarations()[name][route].get('result', {})
    for step, patterns in checks.items():
        for pattern in patterns:
            if not re.search(pattern, outputs.get(step, ''), re.MULTILINE):
                raise ValueError(f'{name} {route} {step}: Result did not match {pattern!r}')


def saved_result_requirements(name: str) -> list[str] | None:
    """The independently declared output that a saved-result verifier must produce."""
    return declarations()[name]['cli'].get('saved_result')


def check_saved_result(name: str, output: str) -> None:
    for pattern in saved_result_requirements(name) or ():
        if not re.search(pattern, output, re.MULTILINE):
            raise ValueError(f'{name}: saved Result did not match {pattern!r}')


def check_notebook(name: str, notebook: dict) -> None:
    """Collect actual stdout under its step anchor in the executed notebook."""
    outputs = {}
    anchor = None
    for cell in notebook['cells']:
        if cell['cell_type'] == 'markdown':
            match = STEP_ANCHOR.search(''.join(cell['source']))
            anchor = match[1] if match else None
        elif anchor is not None:
            outputs[anchor] = outputs.get(anchor, '') + ''.join(
                ''.join(output['text'])
                for output in cell['outputs']
                if output['output_type'] == 'stream' and output['name'] == 'stdout'
            )
    check_output(name, 'python', outputs)


def check(records: dict[str, dict]) -> list[str]:
    """Make every advertised route declare its Result and validate each command inventory."""
    expected = declarations()
    if expected.keys() != records.keys():
        return ['execution.yml: lesson roster disagrees with the records']
    problems = []
    for name, record in records.items():
        declared = expected[name]
        if declared.keys() != set(record['interfaces']):
            problems.append(f'{name}: execution route inventory disagrees with the record')
            continue
        if 'cli' in declared:
            try:
                cli_commands(record)
            except ValueError as error:
                problems.append(str(error))
        problems.extend(
            issue
            for route in ('python', 'app')
            if route in declared
            if (issue := check_result(record, route, declared[route]))
        )
    return problems


def check_result(record: dict, route: str, requirement: dict) -> str | None:
    name = record['id']
    offered = {
        step['id']: step
        for step in record['steps']
        if route in step.get('interfaces', record['interfaces'])
    }
    if list(requirement) == ['manual'] and requirement['manual'].strip():
        return None
    if route == 'python':
        checks = requirement.get('result', {})
        if valid_patterns(checks, set(offered)):
            return None
    if route == 'app':
        cards = {
            step['id']
            for step in offered.values()
            if any(
                {'expectChi2', 'expectPattern'} & card.keys() for card in step.get('callouts', [])
            )
        }
        checks = requirement.get('checkpoints', [])
        if (
            checks
            and set(checks) <= cards
            and ('result' not in requirement or valid_patterns(requirement['result'], set(checks)))
        ):
            return None
    return f'{name}: {route} needs Result evidence on a supported step or a manual inspection note'
