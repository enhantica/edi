"""Stable native case identities for portable cadence snapshots."""

import hashlib
import re

TEXT = r'"((?:[^"\\]|\\.)*)"'
CASE = re.compile(r'(?:TEST_CASE\w*|SCENARIO)\(\s*((?:' + TEXT + r'\s*|[A-Z]+\s*)+)')
MACRO = re.compile(r'#define (\w+)\(([^)]*)\)((?:.*\\\n)*.*)')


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


def declared_cases(source):
    """The case names a native test file declares, those a macro of the file declares included."""

    def name(parts, words):
        return ''.join(
            words.get(word, '') if word else text.replace('\\"', '"').replace('\\\\', '\\')
            for text, word in re.findall(TEXT + r'|([A-Z]+)', parts)
        )

    names = []
    for macro, parameters, body in MACRO.findall(source):
        labels = [word.strip() for word in parameters.split(',')]
        for call in re.findall(r'^' + macro + r'\((.*)\)\s*;?$', source, re.MULTILINE):
            words = {
                word: value.strip().strip('"')
                for word, value in zip(labels, call.split(','), strict=False)
            }
            names += [name(parts[0], words) for parts in CASE.findall(body)]
    return names + [name(parts[0], {}) for parts in CASE.findall(MACRO.sub('', source))]


def native_cases(root):
    """Every declared native case. The runtime table lists only those its writer measured."""
    return [
        identity(path.relative_to(root).as_posix() + '::' + name)
        for path in sorted((root / 'tests').glob('*/cpp/*.cpp'))
        for name in declared_cases(path.read_text(encoding='utf-8'))
    ]
