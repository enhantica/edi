"""Saved revisions, fit history and Text edit through the production Qt window."""

import hashlib
import json
import os
import random
import re
import shutil
import subprocess
import zipfile
from pathlib import Path

import pytest

from tests.fixtures.e04_t1.project_actor import project_actor_case, project_collection
from tests.fixtures.edit_history.generate import (
    FIT_PROJECT,
    PROJECTS,
    saved_bytes,
)

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = json.loads(
    (ROOT / 'tests/fixtures/edit_history/released.json').read_text(encoding='utf-8')
)
# The cell and the atoms, in the structure file of each project here.
PARAMETER_ROW = re.compile(r'^(?:_cell\.|(?:La|Ba|Co|O) (?:La|Ba|Co|O) )[^\n]*$', re.MULTILINE)
ANGLE = '_instrument.setup_monochromator_twotheta'


def run_qt(file, case, directory, *, tutorial_example=None):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'Use the built production Qt runner for each edit history observation'
    runtime = directory / 'runtime'
    runtime.mkdir(mode=0o700)
    collection = directory / 'collection'
    collection.mkdir()
    if tutorial_example:
        project_collection(collection, [project_actor_case(tutorial_example)], published=True)
    else:
        (collection / 'index.json').write_text(
            '{"schema":"edi-data-index/1","entries":[]}', encoding='utf-8'
        )
    catalogue = collection.as_uri() + '/'
    output = subprocess.run(
        [str(runner), '-input', str(file), '-o', '-,txt', case],
        cwd=ROOT,
        env={
            **os.environ,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'XDG_RUNTIME_DIR': str(runtime),
            'EDI_ONLINE_SOURCES': f'cod={catalogue};easydiffraction={catalogue}',
            'EDI_CACHE_DIR': str(directory / 'cache'),
        },
        capture_output=True,
        text=True,
        timeout=45,
        check=False,
    )
    receipt = output.stdout + output.stderr
    assert output.returncode == 0, 'The production Qt case must complete:\n' + receipt
    assert f'PASS   : edi_app::{case}(' in receipt, (
        'The Qt runner must execute the nominated test function:\n' + receipt
    )
    return receipt


def run_history(case, directory, source, **arguments):
    (directory / 'input.json').write_text(
        json.dumps({'source': source.as_uri(), **arguments}), encoding='utf-8'
    )
    test = directory / 'tst_history_driver.qml'
    types = (Path(__file__).parent).as_uri()
    test.write_text(
        f'import "{types}" as Cases\nCases.EditHistoryCase {{ mailbox: Qt.resolvedUrl(".") }}\n',
        encoding='utf-8',
    )
    return run_qt(test, f'EditHistory::test_{case}', directory)


def revision_model(start):
    rng = random.Random(67)  # noqa: S311 - repeatable action sequence
    revisions = [(0, start)]
    index = saved = 0
    operations = (
        ['edit'] * 22
        + ['save', 'undo', 'undo', 'redo', 'edit', 'redo']
        + [rng.choice(('edit', 'edit', 'undo', 'redo', 'save')) for _ in range(40)]
        + ['undo'] * 22
        + ['redo'] * 22
    )
    for serial, operation in enumerate(operations, 1):
        if operation == 'edit':
            revisions[index + 1 :] = [(serial, f'Edited title {serial}')]
            if len(revisions) > 21:
                del revisions[0]
            index = len(revisions) - 1
        elif operation == 'save':
            saved = revisions[index][0]
        elif operation == 'undo':
            index = max(0, index - 1)
        elif operation == 'redo':
            index = min(index + 1, len(revisions) - 1)
        revision, title = revisions[index]
        yield {
            'operation': operation,
            'title': title,
            'modified': revision != saved,
            'undo': index > 0,
            'redo': index < len(revisions) - 1,
        }


def test_history_matches_the_revision_model_across_saves_and_branches(tmp_path):
    source = shutil.copytree(ROOT / PROJECTS['editable'], tmp_path / 'project')
    title = 'Saved title used by the revision model'
    run_history(
        'revision_model',
        tmp_path,
        source,
        startTitle=title,
        operations=list(revision_model(title)),
    )


@pytest.mark.parametrize(
    ('kind', 'values', 'file', 'saved'),
    [
        (
            'title',
            ['First title', 'Second title', 'Last title'],
            'project.edi',
            r'^_metadata\.title\s+"Last title"$',
        ),
        (
            'atom',
            [0.51, 0.52, 0.53],
            'structures/lbco.edi',
            r'^Co Co .* 0\.530*(?:\(\d*\))? Biso$',
        ),
        (
            'fitted',
            [3.881, 3.882, 3.883],
            'structures/lbco.edi',
            r'^_cell\.length_a\s+3\.8830*(?:\(\d*\))?$',
        ),
    ],
    ids=['title', 'atom', 'fitted'],
)
def test_an_edit_after_undo_and_redo_is_saved(tmp_path, kind, values, file, saved):
    project = FIT_PROJECT if kind == 'fitted' else PROJECTS['editable']
    source = shutil.copytree(ROOT / project, tmp_path / 'project')
    run_history('edit_after_redo_is_saved', tmp_path, source, kind=kind, values=values)
    text = (source / file).read_text(encoding='utf-8')
    assert re.search(saved, text, re.MULTILINE), f'The saved file holds the last edit:\n{text}'


def test_undo_restores_the_original_position_and_id_of_a_removed_row(tmp_path):
    source = shutil.copytree(ROOT / PROJECTS['editable'], tmp_path / 'project')
    experiment = source / 'experiments/hrpt.edi'
    text = experiment.read_text(encoding='utf-8')
    old = '_excluded_region.end\n1 0. 5.\n2 165. 180.'
    assert text.count(old) == 1, 'The fixture names the excluded-region loop independently'
    experiment.write_text(
        text.replace(old, '_excluded_region.end\n1 0. 5.\n2 48.25 51.5\n3 165. 180.'),
        encoding='utf-8',
    )
    run_history('excluded_region_position', tmp_path, source)


@pytest.mark.parametrize('name', tuple(PROJECTS))
def test_text_edit_undo_and_redo_preserve_saved_bytes(tmp_path, name):
    source = shutil.copytree(ROOT / PROJECTS[name], tmp_path / 'project')
    outputs = {
        label: tmp_path / label for label in ('before', 'after', 'undone', 'redone', 'undoneAgain')
    }
    run_history(
        'wavelength_roundtrip', tmp_path, source, **{k: p.as_uri() for k, p in outputs.items()}
    )
    for state in ('before', 'after'):
        text = (outputs[state] / 'experiments/hrpt.edi').read_text(encoding='utf-8')
        expected = REFERENCE[name][state]['wavelength']
        tag, value = expected.split()
        assert re.search(rf'^{re.escape(tag)}\s+{re.escape(value)}$', text, re.MULTILINE), (
            'The saved wavelength token matches the independently released writer'
        )
    before, after = (saved_bytes(outputs[state]) for state in ('before', 'after'))
    assert before != after, 'The fixture witnesses a real saved edit'
    for state in ('before', 'after'):
        for path in ('analysis/analysis.edi', 'structures/lbco.edi'):
            # A save keeps a given 90. as typed (ADR-0152 point 7); the released writer wrote 90.
            assert (
                without_end_points(outputs[state] / path)
                == (REFERENCE[name][state]['bytes'][path])
            ), 'Sections outside the edited experiment retain the independently released text'
        structure = (outputs[state] / 'structures/lbco.edi').read_text(encoding='utf-8')
        given = PARAMETER_ROW.findall(
            (ROOT / PROJECTS[name] / 'structures/lbco.edi').read_text(encoding='utf-8')
        )
        assert len(given) == 10 and '_cell.angle_alpha 90.' in given, (
            'The project gives six cell items and four atoms, some with a closing point'
        )
        assert PARAMETER_ROW.findall(structure) == given, (
            'The cell and the atoms nobody changed keep every digit and point (ADR-0152 point 7)'
        )
    for restored, expected in [('undone', before), ('redone', after), ('undoneAgain', before)]:
        assert saved_bytes(outputs[restored]) == expected, (
            'Undo and Redo restore the exact saved bytes apart from documented timestamps'
        )


def test_refused_text_edit_preserves_the_saved_state_and_redo_branch(tmp_path):
    source = shutil.copytree(ROOT / PROJECTS['editable'], tmp_path / 'project')
    run_history(
        'refused_text_leaves_a_redo_branch',
        tmp_path,
        source,
        current=(tmp_path / 'current').as_uri(),
    )


def test_keyboard_undo_stays_local_to_text_until_focus_leaves_it(tmp_path):
    source = shutil.copytree(ROOT / PROJECTS['editable'], tmp_path / 'project')
    metadata = source / 'project.edi'
    title = 'Starting title for keyboard history'
    text = metadata.read_text(encoding='utf-8')
    metadata.write_text(
        re.sub(r'^_metadata\.title[^\n]*', f'_metadata.title "{title}"', text, flags=re.MULTILINE),
        encoding='utf-8',
    )
    run_history('keyboard_focus', tmp_path, source, startTitle=title)


def test_save_as_and_reopen_migrate_a_legacy_experiment_archive(tmp_path):
    fixture = ROOT / 'tests/fixtures/project_schema_history/v5'
    source, destination = (tmp_path / name for name in ('legacy.zip', 'migrated.zip'))
    with zipfile.ZipFile(source, 'w') as archive:
        for path in fixture.rglob('*'):
            if path.is_file():
                archive.write(path, 'legacy' / path.relative_to(fixture))
    original = source.read_bytes()
    run_history(
        'migrate_archive', tmp_path, source, destination=destination.as_uri(), experiment='dream'
    )
    assert source.read_bytes() == original, (
        'Save As leaves the historical source archive untouched'
    )
    with zipfile.ZipFile(destination) as archive:
        experiments = [
            entry
            for entry in archive.namelist()
            if Path(entry).parts[-2:] == ('experiments', 'dream.edi')
        ]
        assert len(experiments) == 1, 'The migrated archive preserves the first experiment'
        experiment = archive.read(experiments[0])
    assert re.search(rb'^_edi\.schema_version\s+6$', experiment, flags=re.MULTILINE), (
        'Save As migrates the archived v5 experiment to the current schema'
    )
    assert b'_instrument_profile.' in experiment and b'_peak.' not in experiment, (
        'The written archive carries the migrated instrument category without the obsolete one'
    )


def test_fit_undo_clears_the_status_and_redo_restores_the_accepted_fit(tmp_path):
    source = shutil.copytree(ROOT / FIT_PROJECT, tmp_path / 'project')
    cell = 'lbco.edi/_cell.length_a'
    run_history(
        'fit_redo',
        tmp_path,
        source,
        before=REFERENCE['fit']['before'][cell],
        after=REFERENCE['fit']['after'][cell],
        tolerance=0.00005,
    )


def without_end_points(path):
    """Fingerprint a file with each whole number's closing point, as in `90.`, taken off."""
    return hashlib.sha256(
        re.sub(
            rb'(?m)(?<=[ \t][0-9])\.(?=[ \t\n])|(?<=[0-9]{2})\.(?=[ \t\n])', b'', path.read_bytes()
        )
    ).hexdigest()


def instrument_angle(path, field=ANGLE):
    text = (path / 'experiments/sample.edi').read_text(encoding='utf-8')
    match = re.search(rf'^{re.escape(field)}\s+([^\s(]+)', text, re.MULTILINE)
    assert match, 'The saved project records the actual calibrated term explicitly'
    return float(match[1])


@pytest.fixture
def calibrated_xray_project(tmp_path):
    fixture = ROOT / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin_sample/project'
    source = shutil.copytree(fixture, tmp_path / 'project')
    return source, instrument_angle(fixture)


def test_text_edit_refuses_deleting_a_listed_angle(tmp_path, calibrated_xray_project):
    source, listed = calibrated_xray_project
    repaired = tmp_path / 'untouched'
    run_history('calibrated_angle_deletion', tmp_path, source, repaired=repaired.as_uri())
    assert instrument_angle(repaired) == listed, (
        'The refused Text edit leaves the independently declared angle unchanged'
    )


def test_reopen_keeps_a_deliberate_zero_for_a_listed_angle(tmp_path, calibrated_xray_project):
    source, _ = calibrated_xray_project
    zero, reopened = (tmp_path / name for name in ('zero', 'reopened'))
    run_history(
        'calibrated_angle_zero', tmp_path, source, zero=zero.as_uri(), reopened=reopened.as_uri()
    )
    assert instrument_angle(zero) == instrument_angle(reopened) == 0, (
        'An explicit zero is serialized as zero and survives a reopen'
    )


def test_reopen_repairs_an_omitted_legacy_calibrated_angle(tmp_path, calibrated_xray_project):
    source, listed = calibrated_xray_project
    experiment = source / 'experiments/sample.edi'
    text = experiment.read_text(encoding='utf-8')
    text = re.sub(
        r'^_instrument_file\.name[^\n]*', '_instrument_file.locked true', text, flags=re.MULTILINE
    )
    text = re.sub(r'^_instrument_file\.format[^\n]*\n', '', text, flags=re.MULTILINE)
    experiment.write_text(
        re.sub(rf'^{re.escape(ANGLE)}[^\n]*\n', '', text, count=1, flags=re.MULTILINE),
        encoding='utf-8',
    )
    repaired = tmp_path / 'repaired'
    run_history('calibrated_angle_legacy', tmp_path, source, repaired=repaired.as_uri())
    recorded = re.search(rf'^"{re.escape(ANGLE)}"\s+(\S+)$', text, re.MULTILINE)
    assert float(recorded[1]) == pytest.approx(listed, abs=1e-9), (
        'The instrument record of the fixture holds the same angle with every digit'
    )
    assert instrument_angle(repaired) == float(recorded[1]), (
        "Reading an absent term in a calibrated legacy project restores the record's own angle"
    )


def test_undoing_report_text_keeps_the_later_published_report(tmp_path):
    source = shutil.copytree(
        ROOT / 'tests/fixtures/report_evolution/project', tmp_path / 'project'
    )
    reports = source / 'reports'
    reports.mkdir()
    (reports / 'report.edi').write_text(
        '_edi.schema_version 3\n_report.html true\n_report.pdf false\n_report.html_offline true\n',
        encoding='utf-8',
    )
    run_history('new_report_survives_undo', tmp_path, source)
    assert len(list(reports.glob('*.html'))) == 1, (
        'Undo preserves the report written after the Text edit'
    )
    assert '_report.html_offline true' in (reports / 'report.edi').read_text(encoding='utf-8'), (
        'Undo still restores the option changed by the earlier Text edit'
    )


@pytest.mark.live_examples('The keyboard tutorial opens a published LBCO example.')
def test_tutorial_keyboard_navigation_is_warning_free_offscreen(tmp_path):
    receipt = run_qt(
        ROOT / 'tests/unit/app/tst_tutorial_navigation.qml',
        'TutorialNavigation::test_arrow_keys_navigate_and_escape_stops',
        tmp_path,
        tutorial_example='pd-neut-cwl_lbco-hrpt',
    )
    warnings = re.findall(
        r'^QWARN\s*:.*(?:raise\(\)|StatusBar\.qml[^\n]*[Aa]nchor)[^\n]*',
        receipt,
        flags=re.MULTILINE,
    )
    assert not warnings, (
        'Offscreen tutorial navigation avoids unsupported window raises and status-bar anchors:\n'
        + '\n'.join(warnings)
    )
