"""Save As only replaces the eligible project file the user confirmed."""

import json
import os
import shutil
import stat
import subprocess
import sys
import zipfile
from pathlib import Path
from time import monotonic, sleep

import edi
import pytest

from tests.fixtures.online_links.project import scan_project, write_members
from tests.fixtures.project_output import command_publication
from tests.system.py import test_new_names_on_any_drive
from tests.system.py.test_command_publication import magnetic_command

command_fault = command_publication.command_fault
unsupported_publication = test_new_names_on_any_drive.unsupported_publication

ROOT = Path(__file__).resolve().parents[3]
OLD = ROOT / 'tests/fixtures/loop_parameter_ids/line-segment'
NEXUS = ROOT / 'tests/fixtures/online_links/public_replay.h5'
PLAIN_HDF5 = ROOT / 'tests/fixtures/project_archive/plain-counts.h5'
REPLACEMENT_ACTOR = json.dumps((ROOT / 'tests/fixtures/app_cases').as_uri())


def linked_reader(folder, target, first_count):
    shutil.copytree(OLD, folder)
    record = folder / 'experiments/bank.edi'
    original = record.read_text(encoding='utf-8')
    header = original.split('loop_\n_data.two_theta', maxsplit=1)[0]
    record.write_text(
        header + f"_data_source.path '{os.path.relpath(target, folder)}'\n",
        encoding='utf-8',
    )
    measured = edi.Project.load(folder).experiments[0].data.intensity_meas
    assert measured[0] == pytest.approx(first_count), 'The linked project reads the selected file'
    return original


def protected_destination(kind, tmp_path):
    destination = tmp_path / 'destination'
    destination.mkdir()
    project = tmp_path / 'working'
    suffix = 'zip' if kind in {'other-zip', 'damaged-zip', 'unreadable'} else 'h5'
    target = destination / f'occupied.{suffix}'
    original = ''
    if kind in {'other-zip', 'damaged-zip', 'unreadable'}:
        if kind == 'other-zip':
            with zipfile.ZipFile(target, 'w') as archive:
                archive.writestr('records/counts.csv', 'x,y\n40,17\n44,9\n')
        else:
            edi.Project.load(OLD).save_as(target)
    elif kind in {'damaged-hdf5', 'project-in-use'}:
        edi.Project.load(OLD).save_as(target)
    elif kind == 'raw-hdf5':
        shutil.copyfile(PLAIN_HDF5, target)
    elif kind != 'new-scan-member':
        shutil.copyfile(NEXUS, target)

    if kind.startswith('damaged-'):
        full = target.read_bytes()
        target.write_bytes(full[: len(full) // 2])
    elif kind == 'counts-referenced-elsewhere':
        linked_reader(tmp_path / 'other-project', target, 1321.0)
    elif kind == 'project-in-use':
        assert edi.Project.load(target).name, 'The protected HDF5 is a readable Edi project'
        linked_reader(project, target, 5.048484848484849)
    elif kind == 'former-measurement':
        original = linked_reader(project, target, 1321.0)
    elif kind == 'new-scan-member':
        members = scan_project(project)
        write_members(project, members)
        shutil.move(project / 'scans/d20', destination / 'scan')
        analysis = project / 'analysis/analysis.edi'
        analysis.write_text(
            analysis.read_text(encoding='utf-8').replace('scans/d20', '../destination/scan'),
            encoding='utf-8',
        )
        destination /= 'scan'
        target = destination / 'occupied.h5'
    return destination, target, project, original


@pytest.mark.parametrize(
    'kind',
    [
        'raw-nexus',
        'raw-hdf5',
        'counts-referenced-elsewhere',
        'new-scan-member',
        'other-zip',
        'damaged-zip',
        'damaged-hdf5',
        'unreadable',
        'former-measurement',
        'project-in-use',
    ],
)
@pytest.mark.parametrize('copy', [False, True], ids=['move', 'copy'])
def test_confirmed_save_as_preserves_an_ineligible_file(tmp_path, kind, copy):
    if kind == 'unreadable' and (os.name == 'nt' or os.geteuid() == 0):
        pytest.skip('The permission control requires an unprivileged POSIX app process')
    host = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert host.is_file(), 'The real archive chooser requires the native application host'
    destination, target, project, original = protected_destination(kind, tmp_path)
    new_member = kind == 'new-scan-member'
    new_counts = '40 17.5 0.7\n44 9.2 1.3\n48 4.5 2.25\n'
    expected = new_counts.encode() if new_member else target.read_bytes()
    names = {path.name for path in destination.iterdir()} | {target.name}
    old_identity = target.stat() if target.exists() else None
    actor = tmp_path / 'tst_archive_eligibility.qml'
    request = {
        'kind': kind,
        'name': target.name,
        'newCounts': new_counts,
        'original': original,
        'firstCount': 5.048484848484849 if kind == 'project-in-use' else 1321.0,
        'suffix': target.suffix[1:],
        'copy': copy,
    }
    actor.write_text(
        f"""import QtQuick
import {REPLACEMENT_ACTOR} as Fixtures
Fixtures.SaveAsEligibilityActor {{
    destination: {json.dumps(destination.as_uri())}
    preparedSource: {json.dumps(project.as_uri() if project.is_dir() else '')}
    request: {json.dumps(request)}
}}
""",
        encoding='utf-8',
    )
    if kind == 'unreadable':
        target.chmod(0)
    try:
        result = subprocess.run(
            [host, '-input', actor, '-o', '-,txt', 'SaveAsEligibility::test_ineligible_archive'],
            capture_output=True,
            encoding='utf-8',
            errors='replace',
            timeout=35,
            check=False,
            env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
        )
        if kind == 'unreadable':
            assert stat.S_IMODE(target.stat().st_mode) == 0, (
                'The save keeps the unreadable file and its mode'
            )
    finally:
        if kind == 'unreadable' and target.exists():
            target.chmod(stat.S_IMODE(old_identity.st_mode))
    found_names = {entry.name for entry in destination.iterdir()}
    assert target.read_bytes() == expected and found_names == names, (
        'The destination and all of its neighboring names survive the refused save'
    )
    if old_identity is not None:
        after = target.stat()
        assert (after.st_dev, after.st_ino) == (old_identity.st_dev, old_identity.st_ino), (
            'The original file remains at the destination'
        )
    assert result.returncode == 0, result.stdout + result.stderr


def test_edi_archive_replaced_while_its_question_is_open(tmp_path):
    host = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert host.is_file(), 'The real archive chooser requires the native application host'
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / 'occupied.zip'
    incoming = tmp_path / 'incoming.zip'
    project = edi.Project.load(OLD)
    project.metadata.description = 'The project originally named in the question'
    project.save_as(target)
    project.metadata.description = 'The newer project installed by the other program'
    project.save_as(incoming)
    expected = incoming.read_bytes()
    request = {'name': target.name, 'suffix': 'zip', 'mailbox': tmp_path.as_uri()}
    actor = tmp_path / 'tst_archive_race.qml'
    actor.write_text(
        f"""import QtQuick
import {REPLACEMENT_ACTOR} as Fixtures
Fixtures.SaveAsEligibilityActor {{
    destination: {json.dumps(destination.as_uri())}
    request: {json.dumps(request)}
}}
""",
        encoding='utf-8',
    )
    log = tmp_path / 'output.log'
    replaced = tmp_path / 'replaced'
    with (
        log.open('wb') as output,
        subprocess.Popen(
            [host, '-input', actor, '-o', '-,txt', 'SaveAsEligibility::test_replaced_edi_archive'],
            stdout=output,
            stderr=subprocess.STDOUT,
            env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
        ) as app,
    ):
        deadline = monotonic() + 15
        try:
            while app.poll() is None and monotonic() < deadline:
                if (tmp_path / 'asked').is_file():
                    incoming.replace(target)
                    replaced.write_text('The different project is now at the chosen path')
                    break
                sleep(0.02)
            status = app.wait(timeout=10)
        finally:
            if app.poll() is None:
                app.kill()
    receipt = log.read_text(encoding='utf-8', errors='replace')
    assert replaced.is_file(), (
        'The real app question must precede the external replacement:\n' + receipt
    )
    assert target.read_bytes() == expected and list(destination.iterdir()) == [target], (
        'The newer Edi archive survives the old confirmation with no staging left beside it'
    )
    assert status == 0, receipt


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_confirmed_save_as_cleans_up_after_failed_exchange(
    tmp_path, command_fault, suffix, request
):
    for lost_reply in (False, True):
        scratch = tmp_path / ('lost-reply' if lost_reply else 'refused')
        scratch.mkdir()
        check_exchange_failure(scratch, command_fault, suffix, lost_reply)
    if suffix == 'zip' and sys.platform == 'linux':
        scratch = tmp_path / 'partial-preservation'
        scratch.mkdir()
        check_exchange_failure(
            scratch,
            command_fault,
            suffix,
            False,
            preservation_fault=request.getfixturevalue('unsupported_publication'),
        )


def check_exchange_failure(
    tmp_path, command_fault, suffix, lost_reply, *, preservation_fault=None
):
    host = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert host.is_file(), 'The archive exchange test needs the actual native app host'
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / f'occupied.{suffix}'
    edi.Project.load(OLD).save_as(target)
    before = target.read_bytes()
    receipt = tmp_path / 'move'
    actor = tmp_path / 'tst_archive_exchange.qml'
    exchanged = json.dumps(lost_reply)
    archive_format = json.dumps(suffix)
    actor.write_text(
        f"""import QtQuick
import edi.app
import {REPLACEMENT_ACTOR} as Fixtures
Fixtures.SaveAsReplaceActor {{
    destination: {json.dumps(destination.as_uri())}
    function test_failed_exchange() {{
        const name = "occupied." + {archive_format};
        const before = bytes(name);
        Session.project.description = description;
        const picker = choose({archive_format}, name);
        const confirm = newNameQuestion();
        press(button(confirm, /^(Yes|Replace|Overwrite)$/i), "Replace starts the write");
        tryVerify(() => !picker.visible && !decision() && !Session.saveGoesOn() &&
                  outcome.count > 0, 5000, "The failed exchange settles");
        compare(outcome.count, 1, "The failed exchange ends exactly once");
        compare(outcome.signalArguments[0][0], false, "The failed exchange reports failure");
        verify(Session.project.modified, "The edit stays available after an exchange failure");
        compare(bytes(name) !== before, {exchanged},
                "The pathname holds the whole archive that was last published");
        if ({json.dumps(preservation_fault is not None)}) {{
            console.info("SAVE_AS_PARTIAL_PRESERVATION " + Session.lastError);
            return;
        }}
        const preserved = preservedFile(name, before, true);
        verify(Session.lastError.includes(preserved),
               "The refusal names the retained earlier archive");
        verify(Session.lastError.includes("could not check whether the new"),
               "The message explains that publication could not be verified");
        if ({exchanged}) {{
            Session.closeProject();
            verify(Session.openProject(location(name)),
                   "The new archive was published whole before the failure reply");
            compare(Session.project.description, description,
                    "The archive at the name contains the complete saved project edit");
        }}
    }}
}}
""",
        encoding='utf-8',
    )
    if preservation_fault is not None:
        fault = {
            'LD_PRELOAD': os.pathsep.join(
                item for item in (str(preservation_fault), os.environ.get('LD_PRELOAD')) if item
            ),
            'EDI_TEST_PUBLICATION_PARENT': str(destination.resolve()),
            'EDI_TEST_PUBLICATION_NAME': 'occupied (replaced ',
            'EDI_TEST_PUBLICATION_RECEIPT': str(receipt),
            'EDI_TEST_PUBLICATION_MODE': 'preserve-copy',
        }
    else:
        operation = (
            'EDI_COMMAND_PUBLICATION_ARCHIVE_LOST_REPLY'
            if lost_reply
            else 'EDI_COMMAND_PUBLICATION_ARCHIVE'
        )
        fault = {
            **command_fault,
            operation: str(target.resolve()),
            'EDI_COMMAND_PUBLICATION_RECEIPT': str(receipt),
        }
    result = subprocess.run(
        [host, '-input', actor, '-o', '-,txt', 'SaveAsReplace::test_failed_exchange'],
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        timeout=30,
        check=False,
        env={
            **os.environ,
            **fault,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
        },
    )
    assert result.returncode == 0, (
        'The actual confirmed archive save must reach refusal: ' + result.stdout
    )
    siblings = sorted(path for path in destination.iterdir() if path != target)
    assert target.is_file() and len(siblings) == 1, (
        'The destination and one preserved file remain after the failed exchange'
    )
    assert siblings[0].name.startswith('occupied (replaced ') and (
        siblings[0].suffix == target.suffix
    ), 'The only other entry is the explicitly named displaced archive'
    if preservation_fault is not None:
        assert receipt.read_text(encoding='utf-8').splitlines() == [
            'earlier archive hard link unsupported',
            'exclusive rename unsupported',
            'hard link unsupported',
            'hard link unsupported',
            'prefix written before ENOSPC',
        ], 'The fault cuts the fallback copy of the earlier archive after it starts writing'
        partial = siblings[0].read_bytes()
        assert 0 < len(partial) <= 64 < len(before) and partial == before[: len(partial)], (
            'The named incomplete file contains the beginning of the old archive'
        )
        assert target.read_bytes() == before, (
            'A failed preservation copy leaves the original destination byte for byte'
        )
        assert (
            f'SAVE_AS_PARTIAL_PRESERVATION The copy at {siblings[0].resolve()} '
            'could not be saved completely. Save under another name.'
        ) in result.stdout, 'The refusal names the actual incomplete copy and says how to proceed'
        return
    assert siblings[0].read_bytes() == before, 'The sibling retains all old archive bytes'
    if lost_reply:
        assert edi.Project.load(target).metadata.description == (
            'The complete incoming project, not the displaced one'
        ), 'The archive opens with the newly published edit after an uncertain failure'
    else:
        assert target.read_bytes() == before, 'A refused exchange leaves the destination unchanged'
    expected = 'project publication refused\n'
    if lost_reply:
        expected = 'project exchanged before the failure reply\n'
    assert receipt.is_file() and receipt.read_text(encoding='utf-8') == expected, (
        'The injected failure crosses the native exchange at the expected point'
    )


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_cli_cannot_replace_an_existing_archive(tmp_path, suffix):
    archive = tmp_path / f'result.{suffix}'
    edi.Project.load(OLD).save_as(archive)
    before = archive.read_bytes()
    command = magnetic_command(tmp_path / 'candidate')
    existing = sorted(tmp_path.iterdir())
    outcome = subprocess.run(
        [sys.executable, '-m', 'edi', *command, '--output', str(archive)],
        capture_output=True,
        text=True,
        timeout=20,
        check=False,
    )
    assert outcome.returncode != 0 and 'already exists' in outcome.stderr, (
        'The real command line refuses an existing output archive without a confirmation'
    )
    assert archive.read_bytes() == before and sorted(tmp_path.iterdir()) == existing, (
        'A noninteractive refusal preserves the old bytes and creates no stage or companion'
    )
