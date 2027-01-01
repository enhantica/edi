"""Permit category movement only when it recovers an immutable prior file hash.

Unit payloads (including loop keys, row order, comments and multiline values)
are never normalized. Layout candidates come from frozen pre-order documents.
This is a byte-regression adapter, not the dictionary-order correctness oracle.
"""

import functools
import hashlib
import itertools
import json
import os
import re
from pathlib import Path

from tests.fixtures.project_categories.profile_spelling import (
    historical_profile_candidates,
    profile_schema_five,
)


def units(data):
    lines = data.splitlines(keepends=True)
    result, head, blank, body = [], [], [], []
    key = None
    quoted = False
    loop_keys = False

    def finish():
        if key is not None:
            while body and not body[-1].strip():
                blank.insert(0, body.pop())
            result.append((key, b''.join(body)))

    prefixes = []
    for line in lines:
        starts = not quoted and (
            line.strip() == b'loop_'
            or (line.startswith(b'_') and not (loop_keys and len(line.split()) == 1))
        )
        if starts:
            finish()
            prefixes.append(b''.join(blank))
            blank.clear()
            body = []
            key = b'loop' if line.strip() == b'loop_' else line.split()[0]
            loop_keys = key == b'loop'
        elif key == b'loop' and loop_keys and line.startswith(b'_'):
            key = b'loop:' + line.split(b'.', 1)[0]
        elif loop_keys and line.strip() and not line.startswith(b'_'):
            loop_keys = False
        if key is None:
            head.append(line)
        else:
            body.append(line)
        if line.startswith(b';'):
            quoted = not quoted
    finish()
    return b''.join(head), result, prefixes, b''.join(blank)


def layout(data):
    head, entries, prefixes, tail = units(data)
    return {
        'head': head.hex(),
        'entries': [
            [key.decode(), prefix.hex()]
            for (key, _), prefix in zip(entries, prefixes, strict=True)
        ],
        'tail': tail.hex(),
    }


def native_edi_bytes(data):
    """Reverse only the Windows text-mode newline transport of EDI output."""
    return data.replace(b'\r\n', b'\n') if os.linesep == '\r\n' else data


def require_saved_spacing(data):
    _, entries, separators, _ = units(native_edi_bytes(data))
    for index in range(1, len(entries)):
        previous, current = entries[index - 1][0], entries[index][0]
        same = (
            not previous.startswith(b'loop:')
            and not current.startswith(b'loop:')
            and previous.split(b'.', 1)[0] == current.split(b'.', 1)[0]
        )
        assert separators[index] == (b'' if same else b'\n'), (
            'Owner Text record item 4: no blank inside scalar categories; one blank between '
            'categories and around loops in the actual saved file'
        )


def check_project_spacing(directory):
    for path in Path(directory).rglob('*.edi'):
        require_saved_spacing(path.read_bytes())


@functools.cache
def layouts():
    return json.loads(Path(__file__).with_name('historical-layouts.json').read_text())['layouts']


@functools.cache
def pin_layouts():
    record = json.loads(Path(__file__).with_name('historical-layouts.json').read_text())
    return {
        digest: record['layouts'][index]
        for digest, index in record.get('pin_layout_indices', {}).items()
    }


@functools.cache
def text_unit_transitions():
    record = json.loads(Path(__file__).with_name('historical-layouts.json').read_text())
    return record.get('text_unit_transitions', {})


def historical_text_units(data, expected):
    projected = data
    for change in text_unit_transitions().get(expected, []):
        before, after = bytes.fromhex(change['before_hex']), bytes.fromhex(change['after_hex'])
        matching = [value for key, value in units(projected)[1] if key.decode() == change['key']]
        if matching != [after] or projected.count(after) != 1:
            return data
        projected = projected.replace(after, before, 1)
    return projected


def same_category_order(keys, old_keys):
    def category(key):
        return key.removeprefix('loop:').split('.', 1)[0]

    shared = set(keys) & set(old_keys)
    return all(
        [key for key in keys if key in shared and category(key) == group]
        == [key for key in old_keys if key in shared and category(key) == group]
        for group in {category(key) for key in shared}
    )


def candidates(data, template=None, *, preferred=None):
    head, entries, _, _ = units(data)
    keys = [key.decode() for key, _ in entries]
    if not keys:
        return  # Opaque documents have no movable category units.
    if len(keys) != len(set(keys)):
        return  # Ambiguous repeated units require a separate explicit oracle.
    payload = {key.decode(): value for key, value in entries}
    choices = [preferred] if preferred is not None else []
    choices += [layout(template), *layouts()] if template is not None else layouts()
    seen_layouts = set()
    for old in choices:
        old_keys = [key for key, _ in old['entries']]
        missing = [key for key in keys if key not in old_keys]
        # These explicitly declared later blocks postdate the frozen archive.
        # Try placement only; acceptance still requires the immutable whole-file hash.
        late = {
            '_calculator.type',
            '_background_estimate.mode',
            '_background_estimate.method',
            'loop:_refln',
            # The inactive-weight adapter restores this retired loop from input.
            'loop:_joint_fit',
        }
        if not set(missing).issubset(late):
            continue
        if not same_category_order(keys, old_keys):
            continue  # The decision moves categories, never the items inside one.
        # Preserve every nonempty preamble line exactly, including its spacing.
        old_head = bytes.fromhex(old['head']).splitlines(keepends=True)
        values = [line for line in head.splitlines(keepends=True) if line.strip()]
        if len(values) != sum(bool(line.strip()) for line in old_head):
            continue
        values = iter(values)
        old_head = b''.join(next(values) if line.strip() else line for line in old_head)
        kept = [(key, bytes.fromhex(prefix)) for key, prefix in old['entries'] if key in payload]
        variants = [kept]
        if missing:
            variants = []
            for position, prefix in itertools.product(range(len(kept) + 1), (b'', b'\n')):
                inserted = [
                    (key, prefix if index == 0 else b'') for index, key in enumerate(missing)
                ]
                variants.append(kept[:position] + inserted + kept[position:])
        for variant in variants:
            if (old_head, tuple(variant), old['tail']) in seen_layouts:
                continue  # Identical layout and payload produce the same complete bytes.
            seen_layouts.add((old_head, tuple(variant), old['tail']))
            yield (
                old_head
                + b''.join(prefix + payload[key] for key, prefix in variant)
                + bytes.fromhex(old['tail'])
            )


def historically_quoted_scalars(data):
    """Restore only the delimiters of the writer that quoted values CIF reads bare."""
    reserved = (b'data_', b'loop_', b'save_', b'global_', b'stop_')
    tags = {
        b'_experiment_type.sample_form',
        b'_experiment_type.beam_mode',
        b'_experiment_type.radiation_probe',
        b'_experiment_type.scattering_type',
        b'_space_group.name_h_m',
        b'_minimizer.stop_rules',
        b'_atom_sites_cartn_transform.axes',
    }
    for key, body in units(data)[1]:
        if key not in tags:
            continue
        match = re.fullmatch(rb'([^ \t\r\n]+[ \t]+)([A-Za-z0-9][A-Za-z0-9_,.+/-]*)(\r?\n)', body)
        if match and not match[2].lower().startswith(reserved) and data.count(body) == 1:
            data = data.replace(body, match[1] + b'"' + match[2] + b'"' + match[3], 1)
    return data


# CIF 2.0 has no bare word with a bracket and keeps bare ? and . for a missing value, so a text
# holding one is saved in quotes since 2026-12-24. Older files have the same text bare.
CIF_TWO_QUOTES = re.compile(rb'(?m)(?<=[ \t])"([^\s"]*[][{}][^\s"]*|[?.])"(?=[ \t]|$)')


def before_cif_two_quotes(data):
    return CIF_TWO_QUOTES.sub(rb'\1', data)


def prior_digest(data, expected, *, template=None, name=None, historical_profile=False):
    options = {'template': template, 'name': name, 'historical_profile': historical_profile}
    if name is None or name.endswith('.edi'):
        bare = before_cif_two_quotes(data)
        if bare != data and digest_before(bare, expected, **options) == expected:
            return expected
    return digest_before(data, expected, **options)


def digest_before(data, expected, *, template, name, historical_profile):
    if name is not None and name.endswith('.edi'):
        data = native_edi_bytes(data)
    digest = hashlib.sha256(data).hexdigest()
    if digest == expected:
        return digest
    if name is not None and not name.endswith('.edi'):
        return digest
    if historical_profile:
        views = historical_profile_candidates(data)
    else:
        views = (profile_schema_five(data),)
    for view in views:
        if hashlib.sha256(view).hexdigest() == expected:
            return expected
        projected = historical_text_units(view, expected)
        for spelling in dict.fromkeys((projected, historically_quoted_scalars(projected))):
            if hashlib.sha256(spelling).hexdigest() == expected:
                return expected
            for before in candidates(spelling, template, preferred=pin_layouts().get(expected)):
                if hashlib.sha256(before).hexdigest() == expected:
                    return expected
    return digest  # Preserve the caller's original failure and diagnostics.


def prior_bytes(data, expected, *, name, historical_profile=False):
    """Recover exact reference bytes only across declared category layout changes."""
    digest = hashlib.sha256(expected).hexdigest()
    projected = prior_digest(
        data, digest, template=expected, name=name, historical_profile=historical_profile
    )
    return expected if projected == digest else data
