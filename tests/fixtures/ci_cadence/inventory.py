"""Stable native case identities for portable cadence snapshots."""

import hashlib
import re

CASE = re.compile(
    r'(?:TEST_CASE|SCENARIO|TEST_CASE_METHOD|TEST_CASE_TEMPLATE)\s*\(\s*(?:\w+\s*,\s*)?'
    r'((?:"(?:[^"\\]|\\.)*"\s*)+)'
)


def identity(node):
    path, separator, name = node.partition('::')
    if separator and path.endswith('.cpp'):
        return path + '::case_' + hashlib.sha256(name.encode()).hexdigest()
    return node


def runtime_table(source):
    lines = []
    for raw in source.splitlines(keepends=True):
        line = raw
        if raw.strip() and not raw.startswith('#'):
            seconds, node = raw.split('\t', 1)
            ending = '\n' if node.endswith('\n') else ''
            line = seconds + '\t' + identity(node.removesuffix('\n')) + ending
        lines.append(line)
    return ''.join(lines)


MACRO = re.compile(r'^#define (\w+)\(([^)]*)\)((?:.*\\\n)*.*)', re.MULTILINE)


def macro_cases(source):
    """Spell out the cases that a file declares through a macro of its own."""
    for name, parameters, body in MACRO.findall(source):
        case = re.search(r'TEST_CASE\(([^()]*)\)', body)
        if case is None:
            continue
        for call in re.finditer(r'^' + name + r'\((.*)\)$', source, re.MULTILINE):
            values = zip(parameters.split(','), call[1].split(','), strict=False)
            spelled = case[1]
            for parameter, value in values:
                spelled = re.sub(r'\b' + parameter.strip() + r'\b', value.strip(), spelled)
            yield f'TEST_CASE({spelled})'


def cpp_cases(path, source):
    """Name the cases a C++ test file declares, for the files whose cases no table lists."""
    source = '\n'.join([source, *macro_cases(source)])
    return {
        identity(
            path + '::' + ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', match[1])).replace('\\"', '"')
        )
        for match in CASE.finditer(source)
    }
