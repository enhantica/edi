"""Independent dictionary and ZIP inputs judge the real project paths."""

import os
import re
import shutil
import subprocess
from pathlib import Path

import edi
import pytest

from tests.conftest import tree_bytes_with_normalized_project_metadata
from tests.fixtures import experiment_blocks
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes, units
from tests.fixtures.project_text.dictionary_reference import reference

ROOT = Path(__file__).resolve().parents[3]
PROJECTS = [
    'pd-neut-cwl_lbco-hrpt',
    'pd-neut-tof_ncaf-wish-5bank_start-5',
    'pd-neut-cwl_cosio-d20_scan-3f',
    'sc-neut-tof_taurine-senju',
    'pd-neut-tof_ferrite-austenite-beer',
]


def category_metadata():
    rows = reference()['categories']
    result = {}
    for row in rows:
        values = [value for value in row.values() if type(value) is int]
        assert len(values) == 1, (
            'The independent dictionary reference declares each category presentation number'
        )
        result[row['edi_name']] = (values[0], len(result))
    return result


def category_runs(text):
    result = []
    multiline = False
    for line in text.splitlines():
        if line.startswith(';'):
            multiline = not multiline
        if multiline:
            continue
        match = re.match(r'^(_[A-Za-z0-9_]+)\.', line)
        if match and (not result or result[-1] != match[1]):
            result.append(match[1])
    return result


def assert_category_order(after, before, order):
    runs = category_runs(after.decode())
    assert runs, 'Every saved EDI datablock contributes categories to the file-order check'

    def carried_units(data):
        return [
            (key, payload)
            for key, payload in units(data)[1]
            if key.removeprefix(b'loop:').split(b'.', 1)[0].decode() not in order
        ]

    assert all(unit in carried_units(before) for unit in carried_units(after)), (
        'Every undeclared category emitted is byte-identical to supplied legacy input; '
        'the writer invents no category outside the dictionary'
    )
    declared = [category for category in runs if category in order]
    assert declared == sorted(declared, key=order.__getitem__), (
        'Every saved EDI datablock follows presentation numbers, '
        'with declaration order breaking ties'
    )


def assert_grouped_category_order(after, before, order):
    original_blocks = experiment_blocks.unpack(before)
    saved_blocks = experiment_blocks.unpack(after)
    assert tuple(saved_blocks) == tuple(original_blocks), (
        'The grouped save preserves the input bank IDs in their original order'
    )
    for bank, block in saved_blocks.items():
        assert_category_order(block, original_blocks[bank], order)


@pytest.mark.parametrize('name', PROJECTS)
def test_every_saved_file_obeys_dictionary_order_and_reopen_fixed_point(tmp_path, name):
    source = ROOT / 'tests/fixtures/projects' / name / 'project'
    assert (source / 'project.edi').is_file(), (
        'Each required reference project exists in this repo'
    )
    supplied = tmp_path / 'supplied'
    shutil.copytree(source, supplied)
    report = supplied / 'reports/report.edi'
    if not report.exists():
        report.parent.mkdir(exist_ok=True)
        report.write_text('_edi.schema_version 3\n_report.html true\n_report.pdf false\n')
    order = category_metadata()
    original = edi.Project.load(supplied)
    first, second = tmp_path / 'first', tmp_path / 'second'
    original.save_as(first)
    packed = experiment_blocks.packed_experiment(source)
    packed_name = packed.relative_to(source) if packed is not None else None
    if packed_name is not None:
        experiment_file = first / packed_name
        assert sorted(experiment_file.parent.glob('*.edi')) == [experiment_file], (
            'The file-order witness saves the named banks into one experiment file'
        )
    reached = set()
    for file in sorted(first.rglob('*.edi')):
        relative = file.relative_to(first)
        input_file = supplied / relative
        before = native_edi_bytes(input_file.read_bytes()) if input_file.is_file() else b''
        after = native_edi_bytes(file.read_bytes())
        if relative == packed_name:
            assert_grouped_category_order(after, before, order)
        else:
            assert_category_order(after, before, order)
        reached.add(relative.parts[0])
    assert {'project.edi', 'structures', 'experiments', 'analysis', 'reports'} <= reached, (
        'The file-order witness reaches project, structure, experiment, analysis and report files'
    )
    edi.Project.load(first).save_as(second)
    assert tree_bytes_with_normalized_project_metadata(first, 'last_modified') == (
        tree_bytes_with_normalized_project_metadata(second, 'last_modified')
    ), 'Opening and saving again preserves every file after the first save in the new order'


@pytest.mark.parametrize(
    'actor',
    [
        'ProjectText::test_apply_and_single_undo',
        *[
            'ProjectText::test_invalid_edits_are_atomic:' + tag
            for tag in (
                'unknown-item',
                'unknown-category',
                'invalid-number',
                'short-loop-row',
                'invalid-block-name',
            )
        ],
        'ProjectText::test_everything_is_read_only',
        'ProjectText::test_syntax_colours',
        'ProjectText::test_project_appearance_survives_structure_switch_and_reopen',
        'ProjectText::test_legacy_appearance_migrates_first_structure_once',
        'ProjectText::test_exact_classic_archive_opens_and_saves',
        'ProjectText::test_report_is_written_inside_opened_zip',
        'ProjectText::test_report_asks_for_location',
    ],
)
def test_real_text_tab_actor(actor):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'Text-tab acceptance uses a freshly built production Qt application'
    result = subprocess.run(
        [
            str(runner),
            '-input',
            str(ROOT / 'tests/unit/app/tst_project_text.qml'),
            '-o',
            '-,txt',
            actor,
        ],
        env={
            **os.environ,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
        },
        cwd=ROOT,
        capture_output=True,
        text=True,
        # Let the complete boundary actor finish; the separate runtime audit still
        # enforces the unchanged per-test bound, with no exception for this actor.
        timeout=90 if actor.endswith('test_exact_classic_archive_opens_and_saves') else 25,
        check=False,
    )
    assert result.returncode == 0, (
        'The real application satisfies its Text-tab acceptance actor: '
        + result.stdout
        + result.stderr
    )
