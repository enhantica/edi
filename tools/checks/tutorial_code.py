#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Tutorial code is code a user copies, so it names every parameter plainly and fits in stages.

Tutorials and lessons name each parameter by plain attribute access, such as
``experiment.instrument_profile.broad_gauss_u.free = True``. Check authored lesson cells and the
Python notebooks generated from them. Site IDs and other data can still be iterated.

A legacy tutorial that fits teaches it in stages: it fits at least twice and frees parameters
after its first fit, so it does not free everything at once.
"""

from __future__ import annotations

import ast
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TUTORIALS = ROOT / 'docs/user/tutorials'
REFLECTION = {
    'getattr',
    'setattr',
    'delattr',
    'attrgetter',
    '__getattr__',
    '__getattribute__',
    '__setattr__',
    '__delattr__',
}
LESSONS = ROOT / 'docs/user/lessons'
DOC_TOOLS = ROOT / 'tools/docs'


def _names(node: ast.expr) -> bool:
    """A literal tuple, list or set of strings."""
    return (
        isinstance(node, (ast.Tuple, ast.List, ast.Set))
        and bool(node.elts)
        and all(isinstance(e, ast.Constant) and isinstance(e.value, str) for e in node.elts)
    )


def _attribute_operator(node: ast.AST) -> str:
    """The spelling of a possible reflection operator or imported alias."""
    if isinstance(node, ast.Name):
        return node.id if isinstance(node.ctx, ast.Load) else ''
    if isinstance(node, ast.Attribute):
        return node.attr
    if isinstance(node, ast.alias):
        return node.name
    return ''


def _attribute_dictionary(node: ast.AST) -> bool:
    if isinstance(node, ast.Subscript):
        selected = node.value
        return _attribute_operator(selected) == '__dict__' or (
            isinstance(selected, ast.Call) and _attribute_operator(selected.func) == 'vars'
        )
    return False


def source_violations(code: str, where: str, *, legacy: bool = False) -> list[str]:
    """Apply the same attribute access rule to every publishing route."""
    try:
        tree = ast.parse(code, where)
    except SyntaxError as error:
        return [f'{where}:{error.lineno}: {error.msg}']
    # A fixed capability probe supports installations that predate a lesson's API.
    capability_probes = {
        node.func
        for node in ast.walk(tree)
        if isinstance(node, ast.Call)
        and _attribute_operator(node.func) == 'hasattr'
        and len(node.args) == 2
        and isinstance(node.args[1], ast.Constant)
        and isinstance(node.args[1].value, str)
    }
    found = []
    for node in ast.walk(tree):
        at = node.iter if isinstance(node, ast.comprehension) else node
        line = f'{where}:{getattr(at, "lineno", 0)}'
        operator = _attribute_operator(node)
        if operator in REFLECTION or (operator == 'hasattr' and node not in capability_probes):
            found.append(f'{line}: {operator} — write the attribute out')
        if _attribute_dictionary(node):
            found.append(f'{line}: attribute dictionary lookup — write the attribute out')
        if legacy and isinstance(node, (ast.For, ast.comprehension)) and _names(node.iter):
            found.append(f'{line}: a loop over written-out names — one parameter per line')
    return found


def violations(path: Path) -> list[str]:
    return source_violations(
        path.read_text(encoding='utf-8'), str(path.relative_to(ROOT)), legacy=True
    )


def lesson_violations(lessons: Path = LESSONS) -> tuple[list[str], int]:
    """Check each source cell as authored and again after notebook generation."""
    if str(DOC_TOOLS) not in sys.path:
        sys.path.insert(0, str(DOC_TOOLS))
    from lesson_pages import load, notebook  # noqa: PLC0415 - not needed by legacy-only callers

    _, records = load(lessons)
    found = []
    count = 0
    for name, record in records.items():
        steps = [step for step in record['steps'] if step.get('python')]
        if not steps:
            continue
        count += 1
        for step in steps:
            location = f'docs/user/lessons/records/{name}.yml {step["id"]} Python'
            found.extend(source_violations(step['python'], location))
        found.extend(source_violations(notebook(record, records), f'generated lesson-{name}.py'))
    return found, count


def _fits(tree: ast.AST) -> list[int]:
    """The lines of the tutorial's ``.fit()`` calls."""
    return sorted(
        node.lineno
        for node in ast.walk(tree)
        if isinstance(node, ast.Call)
        and isinstance(node.func, ast.Attribute)
        and node.func.attr == 'fit'
    )


def _frees(tree: ast.AST) -> list[int]:
    """The lines that free a parameter.

    ``... .free = True``, or in a loop over a group ``... .free = not ...`` (free unless symmetry
    or a constraint holds it).
    """
    return sorted(
        node.lineno
        for node in ast.walk(tree)
        if isinstance(node, ast.Assign)
        and any(isinstance(t, ast.Attribute) and t.attr == 'free' for t in node.targets)
        and (
            (isinstance(node.value, ast.Constant) and node.value.value is True)
            or (isinstance(node.value, ast.UnaryOp) and isinstance(node.value.op, ast.Not))
        )
    )


def stages(path: Path) -> list[str]:
    tree = ast.parse(path.read_text(encoding='utf-8'), str(path))
    fits = _fits(tree)
    if not fits:
        return []
    where = path.relative_to(ROOT)
    found = []
    if len(fits) < 2:
        found.append(f'{where}: fits once; a tutorial fits in at least two stages')
    if not any(line > fits[0] for line in _frees(tree)):
        found.append(f'{where}: frees nothing after its first fit; free one group per stage')
    return found


def main() -> int:
    sources = sorted(TUTORIALS.glob('*.py'))
    if not sources:
        where = TUTORIALS.relative_to(ROOT)
        print(f'tutorial-code: no tutorial sources in {where}', file=sys.stderr)
        return 1
    found = [line for source in sources for line in (*violations(source), *stages(source))]
    lesson_problems, lesson_count = lesson_violations()
    found.extend(lesson_problems)
    for line in found:
        print(line, file=sys.stderr)
    if found:
        return 1
    print(
        f'tutorial-code: checked {len(sources)} legacy tutorials and '
        f'{lesson_count} lesson notebooks'
    )
    return 0


if __name__ == '__main__':
    sys.exit(main())
