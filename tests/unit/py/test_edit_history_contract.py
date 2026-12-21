"""Require a native forward and history witness for every public Edit overload."""

import re
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
FACTORIES = ROOT / 'core/include/edi/edit.hpp'
WITNESSES = ROOT / 'tests/integration/cpp/test_edit_factory_contract.cpp'


def _normalize_types(types):
    return re.sub(r'\s+|\bedi::', '', types)


def test_each_edit_factory_overload_has_an_executable_history_witness():
    definition = FACTORIES.read_text(encoding='utf-8')
    edit = definition.split('class Edit {', 1)[1].split('private:', 1)[0]
    edit = re.sub(r'/\*.*?\*/|//[^\n]*', '', edit, flags=re.DOTALL)
    declared = Counter(re.findall(r'\bstatic\s+Edit\s+(\w+)\s*\(', edit))
    source = WITNESSES.read_text(encoding='utf-8')
    ordinary = re.findall(
        r'^EDIT_WITNESS\((\w+),\s*(\w+)\)\s*\{(.*?)^\}', source, re.MULTILINE | re.DOTALL
    )
    overloads = re.findall(
        r'^EDIT_OVERLOAD\((\w+),\s*(\w+),\s*([^)]*)\)\s*\{(.*?)^\}',
        source,
        re.MULTILINE | re.DOTALL,
    )
    registered = [(name, witness) for name, witness, _ in ordinary] + [
        (name, witness) for name, witness, _, _ in overloads
    ]
    witnessed = Counter(name for name, _ in registered)
    assert declared and len(registered) == len(set(registered)), (
        'The public Edit declaration and uniquely labelled overload witnesses must be discoverable'
    )
    assert declared == witnessed, (
        'Every public Edit overload needs a forward, footprint and transition witness. '
        f'Missing {dict(declared - witnessed)}. Unexpected {dict(witnessed - declared)}.'
    )

    signatures = set()
    for name, count in declared.items():
        if count > 1:
            for args in re.findall(rf'\bstatic\s+Edit\s+{name}\s*\(([^()]*)\)', edit):
                types = re.sub(r'\s+\w+\s*(?=,|$)', '', args)
                signatures.add((name, _normalize_types(types)))
    checked_types = {(name, _normalize_types(types)) for name, _, types, _ in overloads}
    assert checked_types == signatures and len(checked_types) == len(overloads), (
        'Overloaded names must resolve to distinct declared C++ function types. '
        f'Missing {sorted(signatures - checked_types)}. '
        f'Extra {sorted(checked_types - signatures)}.'
    )
    assert all(declared[name] == 1 for name, _, _ in ordinary), (
        'Every call to an overloaded factory must use its explicitly typed function pointer'
    )

    assert all(f'Edit::{name}(' in body for name, _, body in ordinary), (
        'An ordinary witness must invoke the declared factory it names'
    )
    assert all(f'{name}_{witness}(' in body for name, witness, _, body in overloads), (
        'Every overload witness must invoke its own typed callable'
    )
