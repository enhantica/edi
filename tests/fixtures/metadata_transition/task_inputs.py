"""Reverse only complete source pairs for declared stop rules and scan widths."""

import functools
import hashlib
import json
import re
import shlex
import zipfile
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.metadata_transition import schema_six_inputs
from tests.fixtures.metadata_transition.generate_task_inputs import BEER_N2
from tests.fixtures.path_keys import repository_key
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes
from tests.fixtures.project_categories.legacy_cw_projection import restore_legacy_cw_widths
from tests.fixtures.project_categories.profile_spelling import profile_schema_five
from tests.fixtures.stop_defaults import example_inputs
from tools.testing.project_fixtures import recorded_source_path

HERE = Path(__file__).parent


@functools.cache
def rows():
    original = json.loads((HERE / 'task-inputs.json').read_text())['files']
    beer = json.loads((HERE / 'beer-inputs.json').read_text())['files']
    assert set(beer) == {BEER_N2} and BEER_N2 not in original, (
        'The BEER archive adds exactly one input alongside the frozen catalogue pairs'
    )
    return {**original, **beer}


def archived(digest):
    beer = rows()[BEER_N2]
    archive_name = (
        'beer-inputs.zip'
        if digest in {beer['before_sha256'], beer['after_sha256']}
        else 'task-inputs.zip'
    )
    with zipfile.ZipFile(HERE / archive_name) as archive:
        data = archive.read(digest)
    assert hashlib.sha256(data).hexdigest() == digest, (
        'A task input transition must retain its complete independently committed source'
    )
    return data


def previous_bytes(name, data):
    data = example_inputs.composed_bytes(name, data)
    row = rows().get(repository_key(name))
    if row is None:
        return data
    digest = hashlib.sha256(data).hexdigest()
    if digest == row['before_sha256']:
        return archived(row['before_sha256'])
    assert digest == row['after_sha256'], (
        'A live descriptive input must match its entire independently archived source, '
        'including every scientific byte'
    )
    return archived(row['before_sha256'])


def previous_content(data):
    data = example_inputs.previous_content(data)
    digest = hashlib.sha256(data).hexdigest()
    matching = {row['before_sha256'] for row in rows().values() if row['after_sha256'] == digest}
    assert len(matching) <= 1, 'One complete task input cannot have ambiguous historical origins'
    return archived(matching.pop()) if matching else data


def saved_analysis(data, source):
    data = native_edi_bytes(data)
    """Check the declared or legacy stop rule before retaining older saved-byte pins."""
    path = Path(source) / 'analysis/analysis.edi'
    original = path.read_bytes() if path.is_file() else b''
    plural_pattern = rb'(?m)^_minimizer\.stop_rules[ \t]+([^\r\n]+)\r?\n'
    plural = re.findall(plural_pattern, original)
    assert len(plural) <= 1, 'The input stop-rule set is a unique scalar declaration'
    if plural:
        assert not re.search(rb'(?m)^_minimizer\.stop_rule[ \t]', original), (
            'The input must not declare both stop-rule syntaxes'
        )

        def tokens(value):
            scalar = shlex.split(value.decode('utf-8'), comments=True)
            assert len(scalar) == 1, 'A stop-rule set has one unambiguous scalar value'
            choices = scalar[0].split()
            assert len(choices) == len(set(choices))
            assert set(choices) <= {'chi_square_change', 'shift_su'}
            return frozenset(choices)

        expected_set = tokens(plural[0])
        emitted = re.findall(plural_pattern, data)
        assert len(emitted) <= 1, 'The saved stop-rule set is a unique scalar declaration'
        assert (tokens(emitted[0]) if emitted else frozenset()) == expected_set, (
            'The saved stop-rule set must retain every declared choice exactly'
        )
        assert not re.search(rb'(?m)^_minimizer\.stop_rule[ \t]', data)
        return re.sub(plural_pattern, b'', data)
    declared = re.findall(rb'(?m)^_minimizer\.stop_rule[ \t]+([^\r\n]+)', original)
    assert len(declared) <= 1, 'The input stop rule is a unique scalar declaration'
    expected = declared[0].strip() if declared else b'chi_square'
    assert expected in {b'chi_square', b'chi_square_change', b'shift_su'}, (
        'The byte adapter admits only declared stop rules'
    )
    pattern = rb'(?m)^_minimizer\.stop_rule[ \t]+([^\r\n]+)\r?\n'
    actual = re.findall(pattern, data)
    if not actual and expected == b'chi_square':
        return data  # The implicit legacy value keeps its original omitted spelling.
    assert actual == [expected], (
        'The saved stop rule must equal its explicit input or the legacy chi-square default'
    )
    return re.sub(pattern, b'', data)


def saved_beer_exclusion(data, source):
    """Verify the new persisted exclusion before comparing with the original saved bytes."""
    current = schema_six_inputs.previous_profile_bytes(
        BEER_N2, experiment_blocks.read_source(source)
    )
    if previous_bytes(BEER_N2, current) == current:
        return data
    original = (
        b'_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        b'1 20000 40158.2305\n2 130000 180000\n'
    )
    new = original + b'3 40221.93896189016 40221.93896189016\n\n'
    assert data.count(new) == 1, (
        'The saved BEER experiment retains exactly the declared exclusion loop and point'
    )
    return data.replace(new, original + b'\n', 1)


def saved_experiment(data, source):
    """Retain complete historical save comparisons across declared input changes."""
    data = native_edi_bytes(data)
    root = HERE.resolve().parents[2]
    source = Path(source)
    if not source.is_relative_to(root):
        return data
    name = recorded_source_path(source.relative_to(root))
    if name == BEER_N2:
        return saved_beer_exclusion(data, source)
    row = rows().get(name)
    if row is None or row['source_commit'] != 'b9bdbf9a2':
        return data
    previous_bytes(name, schema_six_inputs.previous_profile_bytes(name, source.read_bytes()))
    old, new = (archived(row[key]) for key in ('before_sha256', 'after_sha256'))
    if b'_edi.schema_version 6\n' in data:
        legacy = restore_legacy_cw_widths(profile_schema_five(data))
        epochs = re.findall(rb'(?m)^_edi\.schema_version (\d+)$', old)
        assert epochs == [b'3'] and legacy.count(b'_edi.schema_version 5\n') == 1, (
            'The fixed scan width is compared in its uniquely archived schema-three syntax'
        )
        data = legacy.replace(b'_edi.schema_version 5\n', b'_edi.schema_version 3\n', 1)
    pattern = rb'(?m)^_peak\.broad_lorentz_y[^\r\n]+\r?\n'
    before, after = (re.findall(pattern, text) for text in (old, new))
    assert len(before) == len(after) == 1 and re.findall(pattern, data) == after, (
        'The written scan width must retain its exact declared fixed value and free state'
    )
    return re.sub(pattern, lambda _: before[0], data)
