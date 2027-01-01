"""The versioned machine record preserves captured quantities and closed readers."""

from __future__ import annotations

import ast
import hashlib
import json
import re
import zipfile
from itertools import pairwise
from pathlib import Path

import pytest

from tests.fixtures.c06_t8.capture_later_schema9 import (
    START_CAPTURE_RECORDS,
    remove_appended_cases,
)
from tests.fixtures.e05_t1.project_stephens_units import project as project_stephens_units
from tests.fixtures.metadata_transition import example_starts

ROOT = Path(__file__).resolve().parents[3]
UNKNOWN = 'stopping_rule=none\nstopping_value=nan\nlast_shift_su=nan\n'


def _restore_warning_spelling(name, data, change):
    assert change['source_commit'] == 'a6f0c1dd' and name == 'tests/fixtures/e05_t1/cli.json', (
        'The saved-name warning amendment has one committed authority and document'
    )
    assert hashlib.sha256(data).hexdigest() == change['after_sha256'], (
        'The warning epoch binds the complete current CLI fixture'
    )
    saved = b'Warning: Al2O3.atom_site.Al1.adp_iso = -0.13591'
    older = b'Warning: structures[Al2O3].atom_sites[Al1].adp_iso = -0.13591'
    assert data.count(saved) == 1, 'Exactly one original warning uses the saved parameter name'
    reverted = data.replace(saved, older, 1)
    assert hashlib.sha256(reverted).hexdigest() == change['before_sha256'], (
        'Undoing only the warning name recovers every byte of the prior capture document'
    )
    return reverted


def _restore_capture(text):
    assert text.startswith('schema=9\n'), 'Current fixture projections must declare schema nine'
    if text.splitlines()[1] == 'record=fit':
        assert text.count(UNKNOWN) == 1, 'Unobserved stop metadata must be explicit once'
        rows = text.splitlines()
        index = next(i for i, line in enumerate(rows) if line.startswith('rwp='))
        assert rows[index + 1 : index + 4] == UNKNOWN.splitlines(), (
            'The fit record places the three rows directly after Rwp'
        )
        text = text.replace(UNKNOWN, '')
    return text.replace('schema=9\n', 'schema=8\n', 1)


def _restore_mapping(mapping):
    assert mapping['schema'] == '9', 'Current fixture projections must declare schema nine'
    if mapping['record'] == 'fit':
        keys = list(mapping)
        index = keys.index('rwp')
        expected = [line.split('=', 1) for line in UNKNOWN.splitlines()]
        assert keys[index + 1 : index + 4] == [key for key, _value in expected], (
            'The fit record places the three rows directly after Rwp'
        )
        for key, value in expected:
            assert mapping.pop(key) == value, 'Unobserved stop metadata must be explicit'
    mapping['schema'] = '8'


def _manifest_records(text):
    decoder = json.JSONDecoder()
    if '\n  "cases": [' not in text:
        marker = '\n  "record": '
        start = text.index(marker) + len(marker)
        record, end = decoder.raw_decode(text, start)
        yield None, start, end, '  ', record
        return
    marker = '\n      "record": '
    for match in re.finditer(r'\n      "id": ("[^"\n]+"),', text):
        start = text.index(marker, match.end()) + len(marker)
        record, end = decoder.raw_decode(text, start)
        yield json.loads(match[1]), start, end, '      ', record


def _restore_manifest(text):
    # Keep the large parameter arrays verbatim while reversing just the validated records.
    parts = []
    offset = 0
    for _, start, end, indent, record in _manifest_records(text):
        _restore_mapping(record)
        parts.extend((
            text[offset:start],
            json.dumps(record, indent=2).replace('\n', '\n' + indent),
        ))
        offset = end
    parts.append(text[offset:])
    return ''.join(parts)


def _restore_appended_cases(name, data, appended):
    if name not in appended['sha256']:
        return data
    assert hashlib.sha256(data).hexdigest() == appended['sha256'][name], (
        'The appended report epoch binds the complete current fixture document'
    )
    return remove_appended_cases(name, data, appended['ids'])


def _restore_regeneration(name, data, regenerated, prior_digest):
    if name not in regenerated:
        return data
    assert hashlib.sha256(data).hexdigest() == regenerated[name], (
        'The regeneration must bind all bytes of the current capture'
    )
    with zipfile.ZipFile(ROOT / 'tests/fixtures/c06_t8/later-schema9.zip') as archive:
        restored = archive.read(prior_digest)
    assert hashlib.sha256(restored).hexdigest() == prior_digest, (
        'The regeneration preserves the complete preceding capture in the archive'
    )
    return restored


def _with_recorded_folders(name, data):
    """The header with the example folders of its capture; the tests read fixed copies now."""
    if name != 'tests/fixtures/e05_t1/cli.hpp':
        return data
    include = b'#include "../projects/example_roots.hpp"\n\n'
    fixed = b'EDI_TEST_FIXED_EXAMPLES_DIR "/'
    assert data.count(include) == 1 and b'"docs/user/cli/' not in data, (
        'The generated header names its example folders only through the shared root'
    )
    return data.replace(include, b'').replace(fixed, b'"docs/user/cli/')


def _before_refit(name, later):
    """The capture as the format changes knew it: a later engine's refit replaced all of them."""
    # The renewed factors of the saved projects came after every change of the report's format.
    renewal = later['saved_factor_renewal']
    captured = _restore_regeneration(
        name,
        (ROOT / name).read_bytes(),
        renewal['after_sha256'],
        renewal['before_sha256'].get(name),
    )
    data = _restore_regeneration(
        name,
        project_stephens_units(name, _with_recorded_folders(name, captured), inverse=True),
        later['wish_constraint_recapture']['sha256'],
        later['refit']['after_sha256'].get(name),
    )
    return _restore_regeneration(
        name,
        data,
        later['refit']['after_sha256'],
        later['refit']['before_sha256'].get(name),
    )


def _restore_recaptures(name, data, later, original_digest):
    data = _restore_appended_cases(name, data, later['post_recapture_appends'])
    regenerated = later['ho2banio5_regeneration']['sha256']
    retake = later['example_start_recapture']['sha256']
    data = _restore_regeneration(name, data, retake, regenerated.get(name, original_digest))
    return _restore_regeneration(name, data, regenerated, original_digest)


def _check_schema_nine_captures(later):
    wish = later['wish_constraint_recapture']
    assert wish['source_commit'] == 'e177f640e' and wish['sha256'].keys() == {
        'tests/fixtures/e05_t1/cli.json',
        'tests/fixtures/e05_t1/cli.hpp',
        'tests/fixtures/e05_t1/pd-neut-tof_ho2bacuo5-wish.record',
    }, 'The constraint recapture covers only the WISH fit and its two projections'
    regeneration = later['ho2banio5_regeneration']
    assert regeneration['source_commit'] == '8db1db016' and regeneration['sha256'].keys() == {
        'tests/fixtures/e05_t1/cli.json',
        'tests/fixtures/e05_t1/cli.hpp',
        'tests/fixtures/e05_t1/pd-neut-cwl_ho2banio5-d1b.record',
    }, 'The regeneration admits only the committed Ho2BaNiO5 capture and its two projections'
    retake = later['example_start_recapture']
    assert retake['source_commit'] == example_starts.REVISION and retake['sha256'].keys() == (
        START_CAPTURE_RECORDS | {'tests/fixtures/e05_t1/cli.json', 'tests/fixtures/e05_t1/cli.hpp'}
    ), 'The shifted fit capture is bound to the committed example retake and both projections'
    capture = _before_refit('tests/fixtures/e05_t1/cli.json', later).decode()
    records = list(_manifest_records(capture))
    for name, digest in later['native_records'].items():
        data = _before_refit(name, later)
        archived = _restore_recaptures(name, data, later, digest)
        assert hashlib.sha256(archived).hexdigest() == digest and data.startswith(b'schema=9\n'), (
            'A later native capture binds its own schema-nine epoch and exact captured bytes'
        )
        rows = [record for identity, _, _, _, record in records if identity == Path(name).stem]
        assert (
            len(rows) == 1
            and dict(line.split('=', 1) for line in data.decode().splitlines()) == rows[0]
        ), 'The later schema-nine capture equals its independently committed CLI fixture record'


def test_c06_t8_report_projection_preserves_all_captured_bytes():
    receipt = json.loads((ROOT / 'tests/fixtures/c06_t8/schema9-projection.json').read_text())
    assert receipt['authority'] == '01fd45799', 'Stop metadata must name its committed authority'
    paths = set((ROOT / 'tests/fixtures/e05_t1').glob('*.record'))
    paths.update((ROOT / 'tests/fixtures/e04_t11_wasm').rglob('*native-report.txt'))
    paths.update((ROOT / 'tests/fixtures/web_parallel').glob('*native-report.txt'))
    paths.add(ROOT / 'tests/fixtures/c11_t35_descent_selector/default-record-no-elapsed.txt')
    paths.update(ROOT / f'tests/fixtures/e05_t1/cli.{suffix}' for suffix in ('json', 'hpp'))
    paths.update(ROOT / f'tests/fixtures/e05_t1/{name}.json' for name in ('stops', 'refusal'))
    later = json.loads((ROOT / 'tests/fixtures/c06_t8/later-schema9.json').read_text())
    _check_schema_nine_captures(later)
    assert set(receipt['records']) | set(later['native_records']) == {
        p.relative_to(ROOT).as_posix() for p in paths
    }, 'The version projection must cover every current native and CLI capture exactly'
    for name, hashes in receipt['records'].items():
        actual = _restore_recaptures(
            name,
            _before_refit(name, later),
            later,
            later['appended_cases']['sha256'].get(name),
        )
        actual = _restore_appended_cases(name, actual, later['appended_cases'])
        if name == later['warning_spelling']['file']:
            actual = _restore_warning_spelling(name, actual, later['warning_spelling'])
        if name in later['files']:
            entry = later['files'][name]
            assert hashlib.sha256(actual).hexdigest() == entry['after_sha256'], (
                'The later capture preserves the complete committed current fixture document'
            )
            with zipfile.ZipFile(ROOT / 'tests/fixtures/c06_t8/later-schema9.zip') as archive:
                actual = archive.read(entry['before_sha256'])
            assert hashlib.sha256(actual).hexdigest() == entry['before_sha256'], (
                'The retained format migration binds its entire original fixture document'
            )
        assert hashlib.sha256(actual).hexdigest() == hashes['after_sha256'], (
            'The format projection must retain its exact reviewed output bytes'
        )
        text = actual.decode()
        if name.endswith('.json'):
            restored = _restore_manifest(text)
        elif name.endswith('.hpp'):
            unknown = ',{"stopping_rule","none"},{"stopping_value","nan"},{"last_shift_su","nan"}'
            assert '{"schema","8"}' not in text, 'Generated C++ fixtures must share schema nine'
            restored = text.replace(unknown, '').replace('{"schema","9"}', '{"schema","8"}')
        else:
            restored = _restore_capture(text)
        assert hashlib.sha256(restored.encode()).hexdigest() == hashes['before_sha256'], (
            'Removing only the version projection must recover every original captured byte'
        )


def _reader(path, names):
    tree = ast.parse((ROOT / path).read_text())
    functions = [n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name in names]
    assert {f.name for f in functions} == set(names), (
        'Every selected live reader must be exercised'
    )
    namespace = {'pairwise': pairwise}
    # Exercise the repository-owned readers without importing an unrelated native SDK.
    exec(compile(ast.Module(body=functions, type_ignores=[]), path, 'exec'), namespace)  # noqa: S102
    return namespace


@pytest.mark.parametrize(
    'filename', ['test_c09_t9_output_contract_and_cli.py', 'test_c09_t10_streamed_progress.py']
)
def test_c06_t8_current_readers_accept_ten_and_refuse_nine(filename):
    names = ['_parse_record']
    if filename == 'test_c09_t10_streamed_progress.py':
        names.append('_split_records')
    reader = _reader('tests/system/py/' + filename, names)
    wire = (
        'schema=10\nrecord=progress\niter=1\nrwp=0.125\nreduced_chi_square=2.5\nelapsed_ms=1.000\n'
    )
    _, values = reader['_parse_record'](wire)
    assert values['schema'] == '10', 'The live record reader must accept the new contract version'
    with pytest.raises(AssertionError):
        reader['_parse_record'](wire.replace('schema=10', 'schema=9'))
    if '_split_records' in reader:
        assert reader['_split_records'](wire + wire) == [wire, wire], (
            'The stream boundary must follow the current version without dropping records'
        )
