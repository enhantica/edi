# SPDX-License-Identifier: BSD-3-Clause
"""Opening a one-file project must not make its measured data depend on temporary files."""

import shutil
from pathlib import Path
from zipfile import ZipFile

import edi
import pytest

from tests.conftest import corpus_case_dir

ROOT = Path(__file__).resolve().parents[3]
TEMPLATE = ROOT / 'tests/fixtures/excluded_display/cw-scan'
FRAMES = ('experiments/scan/0.xy', 'experiments/scan/1.xy')
LINK = 'data/observed.xy'


@pytest.fixture
def cleaner(tmp_path, monkeypatch):
    own = tmp_path / 'temporary'
    own.mkdir()
    monkeypatch.setenv('EDI_WORK_DIR', str(own / 'work'))
    for key in ('TMPDIR', 'TMP', 'TEMP'):
        monkeypatch.setenv(key, str(own))
    return own.resolve()


def authored_project(parent, kind):
    folder = shutil.copytree(TEMPLATE, parent / 'authored')
    experiment = folder / 'experiments/pattern.edi'
    text = experiment.read_text(encoding='utf-8').replace('phase 1\n', 'phase 1()\n', 1)
    analysis = folder / 'analysis/analysis.edi'
    if kind == 'linked':
        data = folder / LINK
        data.parent.mkdir()
        shutil.copyfile(folder / FRAMES[0], data)
        shutil.rmtree((folder / FRAMES[0]).parent)
        analysis.write_text('_edi.schema_version 3\n_fitting_mode.type single\n', encoding='utf-8')
        text, separator, _ = text.partition('loop_\n_data.two_theta\n')
        assert separator, 'The fixture has one inline measured table to replace with a file link'
        text += f'_data_source.path {LINK}\n'
    if kind == 'scan':
        second = folder / FRAMES[1]
        pattern = second.read_bytes()
        first_intensity = b'\n10 100 2\n'
        assert first_intensity in pattern, 'The fixture has a known authored scan observation'
        second.write_bytes(pattern.replace(first_intensity, b'\n10 319 2\n', 1))
    analysis.write_text(
        analysis.read_text(encoding='utf-8') + '_minimizer.max_iterations 2\n',
        encoding='utf-8',
    )
    experiment.write_text(text, encoding='utf-8')
    return folder


def read_members(folder, paths):
    return {name: (folder / name).read_bytes() for name in paths if (folder / name).is_file()}


def unpacked_project(target, cleaner, before):
    if target.is_dir():
        return target.resolve()
    # The archive is the public location. Find the working copy in this case's temp area.
    opened = {path.parent for path in cleaner.rglob('project.edi')} - before
    assert len(opened) == 1, (
        f'Opening {target.name} must create one working project, found {opened}'
    )
    return opened.pop().resolve()


def open_project(target, cleaner):
    before = {path.parent for path in cleaner.rglob('project.edi')}
    project = edi.Project.load(target)
    return project, unpacked_project(target, cleaner, before)


def opened_archive(tmp_path, cleaner, extension, kind, *, spare=False):
    authored = authored_project(tmp_path, kind)
    if spare:
        add_inline_experiment(authored / 'experiments/standby.edi', 'standby', '218')
    paths = FRAMES if kind == 'scan' else (LINK,)
    expected = read_members(authored, paths)
    assert tuple(expected) == paths, 'The authored witness supplies every measured input'
    place = tmp_path / 'published'
    place.mkdir()
    original = place / f'source.{extension}'
    edi.Project.load(authored).save_as(original)
    project, working = open_project(original, cleaner)
    assert working.is_relative_to(cleaner) and working != original, (
        'A real archive opened into an isolated folder that the cleaner may remove'
    )
    assert read_members(working, paths) == expected, (
        'The opened archive actually contains the complete authored measured bytes'
    )
    return original, project, working, expected


def cleaned(working, names, loss):
    if loss == 'folder':
        shutil.rmtree(working)
    elif loss == 'all-files':
        for path in working.rglob('*'):
            if path.is_file():
                path.unlink()
    else:
        for name in names[:1] if loss == 'one' else names:
            (working / name).unlink()
    left = tuple(name for name in names if (working / name).is_file())
    assert left == (names[1:] if loss == 'one' else ()), (
        'The fixture removes exactly the requested measured members before saving'
    )
    assert working.exists() == (loss != 'folder'), (
        'Only the whole-folder case removes the unpack directory itself'
    )


def destination(original, route):
    if route == 'save':
        return original
    return original.parent / ('saved' if route == 'folder' else f'saved.{route}')


def save(project, original, target, *, overwrite=False):
    if target == original:
        project.save(overwrite=overwrite)
    else:
        project.save_as(target)


def require_output(target, expected, title, cleaner):
    reopened, working = open_project(target, cleaner)
    if target.suffix == '.zip':
        with ZipFile(target) as archive:
            for name, saved in expected.items():
                assert archive.namelist().count(name) == 1, (
                    f'The ZIP must contain measured member {name} exactly once'
                )
                assert archive.read(name) == saved, f'The ZIP measured member {name} has changed'
    for name, saved in expected.items():
        member = working / name
        assert member.is_file(), f'The reopened project is missing measured member {name}'
        assert member.read_bytes() == saved, f'The reopened measured member {name} has changed'
    assert reopened.metadata.title == title, (
        'The new publication holds the edit as well as the data'
    )
    if LINK in expected:
        assert next(iter(reopened.experiments['pattern'].data.intensity_meas)) == 100, (
            'The reopened linked experiment reads the authored first intensity'
        )
    return working


@pytest.mark.parametrize('extension', ['zip', 'h5'])
@pytest.mark.parametrize('kind', ['scan', 'linked'])
def test_save_keeps_measured_members_in_an_uncleaned_archive(tmp_path, cleaner, extension, kind):
    original, project, _, expected = opened_archive(tmp_path, cleaner, extension, kind)
    project.metadata.title = 'An ordinary save'
    project.save()
    require_output(original, expected, 'An ordinary save', cleaner)


CORPUS_SCAN = 'cosio-d20-scan-3f'
CORPUS_FRAMES = tuple(
    f'experiments/d20_scan/{name}.dat' for name in ('all594687', 'all594791', 'all594842')
)


def opened_corpus_archive(tmp_path, cleaner, extension):
    project_folder = corpus_case_dir(CORPUS_SCAN) / 'project'
    expected = read_members(project_folder, CORPUS_FRAMES)
    assert tuple(expected) == CORPUS_FRAMES, 'The pinned corpus supplies the three authored frames'
    place = tmp_path / 'published'
    place.mkdir()
    original = place / f'source.{extension}'
    edi.Project.load(project_folder).save_as(original)
    project, working = open_project(original, cleaner)
    assert read_members(working, expected) == expected, (
        'The opened scan archive contains the exact corpus measurements'
    )
    return original, project, working, expected


def fit_witness(project, working):
    completed = []
    project.fit_sequential(on_file_complete=completed.append)
    assert [Path(row.file_name).name for row in completed] == [
        Path(name).name for name in CORPUS_FRAMES
    ] and all(row.converged and row.iterations > 0 for row in completed), (
        'The real fit converges for each authored scan point before cleanup'
    )
    results = working / 'analysis/results.csv'
    assert results.is_file(), 'The real scan fit writes its result rows'
    return results.read_bytes()


ARCHIVE_LOSSES = [
    ('scan', 'one'),
    ('scan', 'all-measured'),
    ('scan', 'all-files'),
    ('scan', 'folder'),
    ('linked', 'one'),
    ('linked', 'all-files'),
    ('linked', 'folder'),
]
# Loss of a freshly written results.csv is its own case. These after-fit scan rows retain it.
MEASURED_LOSSES = [
    pytest.param(kind, loss, fit, id=f'{kind}-{loss}-{"after" if fit else "before"}')
    for kind, loss in ARCHIVE_LOSSES
    for fit in (False, True)
    if not fit or (kind == 'scan' and loss in {'one', 'all-measured'})
]


def save_note(message):
    return str(message).replace('\\', '/')


def unchanged_archive(original, before):
    assert set(original.parent.iterdir()) == {original}, (
        'A refused save leaves no replacement destination or draft beside the source'
    )
    assert original.read_bytes() == before, 'A refused save leaves the archive byte for byte'


@pytest.mark.parametrize('extension', ['zip', 'h5'])
@pytest.mark.parametrize(('kind', 'loss', 'fit_first'), MEASURED_LOSSES)
def test_in_place_save_never_publishes_a_smaller_archive(
    tmp_path, cleaner, extension, kind, loss, fit_first
):
    if fit_first:
        original, project, working, expected = opened_corpus_archive(tmp_path, cleaner, extension)
        results = fit_witness(project, working)
    else:
        original, project, working, expected = opened_archive(tmp_path, cleaner, extension, kind)
        results = None
    original_bytes = original.read_bytes()
    cleaned(working, tuple(expected), loss)
    edited_title = 'Saved after the working folder was cleaned'
    project.metadata.title = edited_title
    try:
        project.save()
    except edi.IoError as refusal:
        note = save_note(refusal)
        assert next(iter(expected)) in note, 'The refusal names a missing measured member'
        unchanged_archive(original, original_bytes)
    else:
        saved = require_output(original, expected, edited_title, cleaner)
        if results is not None:
            assert (saved / 'analysis/results.csv').read_bytes() == results, (
                'Successful in-place Save preserves the real after-fit rows byte for byte'
            )


def install_rival_archive(tmp_path, cleaner, original, original_members, member=FRAMES[0]):
    rival = tmp_path / 'rival'
    rival.mkdir()
    folder = authored_project(rival, 'scan')
    prior = b'\n10 100 2\n' if member == FRAMES[0] else b'\n10 319 2\n'
    rival_bytes = original_members[member].replace(prior, b'\n10 715 2\n', 1)
    assert rival_bytes != original_members[member], (
        'The foreign project changes the observation at the same member name'
    )
    (folder / member).write_bytes(rival_bytes)
    replacement = rival / original.name
    edi.Project.load(folder).save_as(replacement)
    _, rival_working = open_project(replacement, cleaner)
    assert (rival_working / member).read_bytes() == rival_bytes, (
        'The competing complete project contains different data under the expected member name'
    )
    replacement.replace(original)
    return original.read_bytes()


@pytest.mark.parametrize('extension', ['zip', 'h5'])
def test_replacing_a_foreign_archive_does_not_authorize_using_its_member(
    tmp_path, cleaner, extension
):
    original, project, working, expected = opened_archive(tmp_path, cleaner, extension, 'scan')
    foreign = install_rival_archive(tmp_path, cleaner, original, expected)
    member = FRAMES[0]
    (working / member).unlink()

    with pytest.raises(edi.IoError, match=r'(?i)changed'):
        project.save()
    unchanged_archive(original, foreign)
    with pytest.raises(edi.IoError) as refusal:
        project.save(overwrite=True)
    assert member in save_note(refusal.value), (
        'Even with overwrite confirmed, refusal names the member of the original project'
    )
    assert not (working / member).exists(), (
        'The live project cannot take replacement measurements from the rival'
    )
    unchanged_archive(original, foreign)


def emitted_messages(capture, warnings):
    captured = capture.readouterr()
    return save_note(
        '\n'.join([captured.out, captured.err, *(str(item.message) for item in warnings)])
    )


@pytest.mark.parametrize('extension', ['zip', 'h5'])
@pytest.mark.parametrize('route', ['zip', 'h5', 'folder'])
def test_save_as_keeps_available_data_and_names_an_unrecoverable_member(
    tmp_path, cleaner, capfd, recwarn, extension, route
):
    original, project, working, expected = opened_archive(tmp_path, cleaner, extension, 'scan')
    foreign = install_rival_archive(tmp_path, cleaner, original, expected)
    missing, kept = FRAMES
    (working / missing).unlink()
    title = 'Rescue the edits and available measurements'
    project.metadata.title = title
    target = destination(original, route)
    capfd.readouterr()
    recwarn.clear()

    project.save_as(target)

    assert missing in emitted_messages(capfd, recwarn), (
        'Save As warns which measured member is missing in the fresh copy'
    )
    recwarn.clear()
    reopened, saved = open_project(target, cleaner)
    assert missing not in emitted_messages(capfd, recwarn), (
        'Reopening the copy does not repeat the measured-member warning from Save As'
    )
    assert not (saved / missing).exists(), (
        'The incomplete copy does not silently take the foreign measurement'
    )
    assert (saved / kept).read_bytes() == expected[kept], (
        'The still-available measured member keeps all its bytes'
    )
    assert reopened.metadata.title == title, 'The fresh copy preserves the unsaved edit'
    assert original.read_bytes() == foreign, 'Rescuing to a new name never touches the rival'


@pytest.mark.parametrize('extension', ['zip', 'h5'])
@pytest.mark.parametrize('route', ['save', 'folder'])
def test_save_does_not_block_on_an_unread_side_file(
    tmp_path, cleaner, capfd, recwarn, extension, route
):
    folder = authored_project(tmp_path, 'scan')
    member = 'analysis/reader-notes.txt'
    side = b'A side note that none of the project records use.\n'
    (folder / member).write_bytes(side)
    source = tmp_path / f'source.{extension}'
    expected = read_members(folder, FRAMES)
    edi.Project.load(folder).save_as(source)
    project, working = open_project(source, cleaner)
    assert (working / member).read_bytes() == side, (
        'The source archive actually contains the optional unread side file'
    )
    (working / member).unlink()
    title = 'An optional side note does not strand edits'
    project.metadata.title = title
    target = destination(source, route)
    capfd.readouterr()
    recwarn.clear()

    save(project, source, target)

    said = emitted_messages(capfd, recwarn)
    saved = require_output(target, expected, title, cleaner)
    if (saved / member).exists():
        assert (saved / member).read_bytes() == side, (
            'A saved side note retains its original bytes'
        )
    assert member not in said, 'Saving does not warn about a file the project never reads'


@pytest.mark.parametrize('extension', ['zip', 'h5'])
@pytest.mark.parametrize('route', ['save', 'zip', 'folder'])
def test_save_handles_new_fit_results_missing_from_both_locations(
    tmp_path, cleaner, capfd, recwarn, extension, route
):
    original, project, working, expected = opened_corpus_archive(tmp_path, cleaner, extension)
    initial = original.read_bytes()
    member = 'analysis/results.csv'
    results = working / member
    assert not results.exists(), 'The opened archive has none of the new fit results'
    authored = fit_witness(project, working)
    assert all(Path(name).name.encode() in authored for name in CORPUS_FRAMES), (
        'The newly fitted results contain all three authored points'
    )
    results.unlink()
    assert original.read_bytes() == initial, (
        'The working result went missing before it could enter the still-intact archive'
    )
    if route == 'save':
        with pytest.raises(edi.IoError) as refusal:
            project.save()
        assert member in save_note(refusal.value), (
            'In-place Save names the newly fitted result that neither place can supply'
        )
        unchanged_archive(original, initial)
        return

    title = 'Rescue edits when new fit results went missing'
    project.metadata.title = title
    target = destination(original, route)
    capfd.readouterr()
    recwarn.clear()
    project.save_as(target)
    assert member in emitted_messages(capfd, recwarn), (
        'The new-name save names the newly fitted results it could not carry'
    )
    recwarn.clear()
    reopened, saved = open_project(target, cleaner)
    assert member not in emitted_messages(capfd, recwarn), (
        'Reopening the copy does not repeat the lost-results warning from Save As'
    )
    assert reopened.metadata.title == title, 'The rescue retains the actual metadata edit'
    assert read_members(saved, expected) == expected, (
        'Recovery retains every authored measurement byte for byte'
    )
    assert not (saved / member).exists(), 'The rescue does not fabricate a fitted row'
    assert original.read_bytes() == initial, (
        'The new-name rescue leaves the earlier archive intact'
    )


@pytest.mark.parametrize('extension', ['zip', 'h5'])
def test_repeated_save_cannot_discard_the_archived_fit_results(
    tmp_path, cleaner, capfd, recwarn, extension
):
    original, project, working, expected = opened_corpus_archive(tmp_path, cleaner, extension)
    authored = fit_witness(project, working)
    project.save()
    earlier = original.read_bytes()
    project, working = open_project(original, cleaner)
    member = 'analysis/results.csv'
    results = working / member
    assert results.read_bytes() == authored, (
        'The original archive actually holds the finished result rows'
    )
    results.unlink()
    title = 'Edits made after the results disappeared'
    project.metadata.title = title

    for attempt in range(1, 4):
        with pytest.raises(edi.IoError) as refusal:
            project.save()
        note = save_note(refusal.value)
        assert member in note, f'Save {attempt} names the same missing fitted results'
        if attempt == 1:
            assert 'kept as it is' in note and 'under a new name' in note, (
                'The first refusal says the earlier archive was kept and offers a fresh name'
            )
        unchanged_archive(original, earlier)

    saved = tmp_path / f'rescued.{extension}'
    capfd.readouterr()
    recwarn.clear()
    project.save_as(saved)
    assert member in emitted_messages(capfd, recwarn), (
        'Save As succeeds and names the fitted results it could not carry'
    )
    rescued = require_output(saved, expected, title, cleaner)
    assert not (rescued / member).exists(), 'The new archive does not invent replacement results'
    unchanged_archive(original, earlier)


@pytest.mark.parametrize('extension', ['zip', 'h5'])
def test_continuing_a_partial_scan_does_not_forget_missing_archive_notes(
    tmp_path, cleaner, extension
):
    original, project, working, _ = opened_corpus_archive(tmp_path, cleaner, extension)
    points = [Path(name).name for name in CORPUS_FRAMES]
    completed = []
    project.fit_sequential(
        on_file_complete=completed.append, should_cancel=lambda: len(completed) >= 2
    )
    assert [Path(row.file_name).name for row in completed] == points[:2], (
        'The original scan is stopped after publishing two of its three points'
    )

    name = 'analysis/scan-notes.csv'
    # The fixture supplies one valid note for an already completed point.
    notes = (
        f'file_path,negative_points,skipped_dataset,refusal\n{CORPUS_FRAMES[1]},0,False,\n'
    ).encode()
    (working / name).write_bytes(notes)
    project.save()
    earlier = original.read_bytes()
    project, working = open_project(original, cleaner)
    assert (working / name).read_bytes() == notes, (
        'The original archive really holds the note for the completed point'
    )
    rows = (working / 'analysis/results.csv').read_bytes()
    (working / name).unlink()

    with pytest.raises(edi.IoError) as refusal:
        project.save()
    assert name in save_note(refusal.value), 'The first Save names the missing archived notes'
    unchanged_archive(original, earlier)

    completed.clear()
    project.fit_sequential(on_file_complete=completed.append)
    assert [Path(row.file_name).name for row in completed] == points[2:], (
        'Continue fits only the outstanding third point'
    )
    assert (working / 'analysis/results.csv').read_bytes().startswith(rows), (
        'The continuation keeps the published rows byte for byte'
    )
    continued_notes = working / name
    assert not continued_notes.is_file() or continued_notes.read_bytes() != notes, (
        'Continue did not restore the missing observation note'
    )
    with pytest.raises(edi.IoError) as refusal:
        project.save()
    assert name in save_note(refusal.value), 'Continue cannot authorize dropping the missing notes'
    unchanged_archive(original, earlier)


@pytest.mark.parametrize('extension', ['zip', 'h5'])
def test_scan_fit_refuses_a_required_point_missing_from_both_locations(
    tmp_path, cleaner, extension
):
    original, project, working, _ = opened_corpus_archive(tmp_path, cleaner, extension)
    before = original.read_bytes()
    moved = tmp_path / f'moved.{extension}'
    original.rename(moved)
    missing = CORPUS_FRAMES[-1]
    (working / missing).unlink()
    completed = []

    with pytest.raises((edi.IoError, ValueError)) as refusal:
        project.fit_sequential(on_file_complete=completed.append)

    assert missing in save_note(refusal.value), 'The fit refusal names the missing measured point'
    assert not completed and not (working / 'analysis/results.csv').exists(), (
        'The remaining point cannot advance fitting or publish a partial result'
    )
    assert moved.read_bytes() == before and not original.exists(), (
        'The move leaves the whole earlier archive and fitting cannot recreate the old name'
    )


def add_inline_experiment(path, name, intensity):
    source = (TEMPLATE / 'experiments/pattern.edi').read_text(encoding='utf-8')
    assert '\n10 100 2\n' in source, 'The fixture has a known authored observation'
    path.write_text(
        source.replace('data_pattern', f'data_{name}', 1).replace(
            '\n10 100 2\n', f'\n10 {intensity} 2\n'
        ),
        encoding='utf-8',
    )


@pytest.mark.parametrize('extension', ['zip', 'h5'])
@pytest.mark.parametrize('route', ['save', 'folder'])
@pytest.mark.parametrize('edit', ['delete', 'replace'])
def test_save_does_not_restore_deliberately_removed_data(
    tmp_path, cleaner, extension, route, edit
):
    original, project, working, _ = opened_archive(
        tmp_path, cleaner, extension, 'linked', spare=True
    )
    if edit == 'delete':
        project.experiments.remove('pattern')
    else:
        project.experiments['pattern'].data = edi.PdCwlData(
            two_theta=[10.0, 10.5, 11.0],
            intensity_meas=[417.0, 418.0, 419.0],
            intensity_meas_su=[2.0, 2.0, 2.0],
        )
    (working / LINK).unlink()
    target = destination(original, route)
    save(project, original, target)
    reopened, final_folder = open_project(target, cleaner)
    assert not (final_folder / LINK).exists(), (
        'A previously archived member whose experiment no longer uses it must stay removed'
    )
    expected = {'standby', 'pattern'} if edit == 'replace' else {'standby'}
    assert set(reopened.experiments.keys()) == expected, (
        'The saved project retains exactly the intended experiments'
    )
    assert next(iter(reopened.experiments['standby'].data.intensity_meas)) == 218, (
        'The unrelated experiment retains its authored measurement'
    )
    if edit == 'replace':
        assert list(reopened.experiments['pattern'].data.intensity_meas) == [
            417.0,
            418.0,
            419.0,
        ], 'The existing experiment reopens with the replacement measurements'
