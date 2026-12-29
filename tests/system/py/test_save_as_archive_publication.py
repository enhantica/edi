"""A declined native archive exchange preserves the actual destination."""

import json
import os
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from tests.fixtures.project_output import command_publication
from tests.system.py.test_command_publication import magnetic_command

command_fault = command_publication.command_fault

ROOT = Path(__file__).resolve().parents[3]
OLD = ROOT / 'tests/fixtures/loop_parameter_ids/line-segment'


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_confirmed_save_as_cleans_up_after_failed_exchange(tmp_path, command_fault, suffix):
    host = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert host.is_file(), 'The archive exchange test needs the actual native app host'
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / f'occupied.{suffix}'
    edi.Project.load(OLD).save_as(target)
    before = target.read_bytes()
    receipt = tmp_path / 'move'
    actor = tmp_path / 'tst_archive_exchange.qml'
    fixture_import = json.dumps((ROOT / 'tests/fixtures/app_cases').as_uri())
    directory = json.dumps(destination.as_uri())
    archive_format = json.dumps(suffix)
    actor.write_text(
        f"""import QtQuick
import edi.app
import {fixture_import} as Fixtures
Fixtures.SaveAsReplaceActor {{
    destination: {directory}
    function test_failed_exchange() {{
        const name = "occupied." + {archive_format};
        const before = bytes(name);
        Session.project.description = description;
        const picker = choose({archive_format}, name);
        const confirm = newNameQuestion();
        press(button(confirm, /^(Yes|Replace|Overwrite)$/i), "Replace starts the write");
        tryVerify(() => !picker.visible && !decision() && !Session.saveGoesOn() &&
                  finished.count > 0, 5000, "The failed exchange settles");
        compare(finished.count, 1, "The failed exchange ends exactly once");
        compare(finished.signalArguments[0][0], false, "The failed exchange reports failure");
        verify(Session.project.modified, "The edit stays available after an exchange failure");
        compare(bytes(name), before, "A failed exchange leaves the old archive byte for byte");
        allLeft(name);
    }}
}}
""",
        encoding='utf-8',
    )
    result = subprocess.run(
        [host, '-input', actor, '-o', '-,txt', 'SaveAsReplace::test_failed_exchange'],
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        timeout=30,
        check=False,
        env={
            **os.environ,
            **command_fault,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'EDI_COMMAND_PUBLICATION_ARCHIVE': str(target.resolve()),
            'EDI_COMMAND_PUBLICATION_RECEIPT': str(receipt),
        },
    )
    assert target.read_bytes() == before and list(destination.iterdir()) == [target], (
        'Independent disk observation must find the old bytes and no leftover stage'
    )
    assert result.returncode == 0, (
        'The actual confirmed archive save must reach refusal: ' + result.stdout
    )
    assert receipt.is_file() and receipt.read_text(encoding='utf-8') == (
        'project publication refused\n'
    ), 'The injected failure must cross the actual native exchange of the chosen archive'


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
