"""List the parameters of every object, let them go, then the project: let_go.py <project folder>.

Runs in a process of its own, because a wrong release may end the process. Prints one JSON line:
the kinds of objects that were asked, and those whose parameters changed by being listed.
"""

import gc
import json
import sys

import edi


def children(node):
    """Yield the objects of edi that belong to `node`: its categories and the rows of its lists."""
    for name in dir(node):
        if name.startswith('_') or name.endswith('parameters'):
            continue
        try:
            value = getattr(node, name)
        except (AttributeError, RuntimeError, ValueError):
            continue  # not offered for this kind of experiment
        if callable(value) or isinstance(value, (str, bytes, int, float)):
            continue
        rows = [value]
        if not hasattr(value, 'parameters'):
            try:
                rows = list(value)
            except TypeError:
                continue
        yield from (row for row in rows if hasattr(type(row), 'parameters'))


def said(node):
    return repr([(one.name, one.value, one.free) for one in node.parameters])


def main(folder):
    project = edi.Project.load(folder)
    blocks = [*project.structures, *project.experiments]
    nodes = [*(node for block in blocks for node in children(block)), *blocks, project]
    kinds, changed = set(), set()
    for node in nodes:
        kinds.add(type(node).__name__)
        first = said(node)
        gc.collect()
        if said(node) != first:
            changed.add(type(node).__name__)
    del blocks, node, nodes, project
    gc.collect()
    # New objects take the memory of whatever was freed.
    others = [bytes(size) for size in range(1, 3000)]
    again = edi.Project.load(folder)
    del again, others
    print(json.dumps({'kinds': sorted(kinds), 'changed': sorted(changed)}))


if __name__ == '__main__':
    main(*sys.argv[1:])
