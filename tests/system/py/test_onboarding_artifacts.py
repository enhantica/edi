"""Artifact and launcher contracts independent of an application test host."""

import json
import os
import re
import subprocess
from pathlib import Path

import yaml

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]
SOURCE = Path(os.environ.get('EDI_ONBOARDING_SOURCE_ROOT', ROOT))


def test_citation_placeholder_has_one_machine_readable_source():
    path = SOURCE / 'CITATION.cff'
    assert path.is_file(), 'The published citation has one committed CITATION.cff source'
    citation = yaml.safe_load(path.read_text())
    assert isinstance(citation, dict), 'The citation source is a structured CFF document'
    for field in ['cff-version', 'message', 'title', 'authors', 'doi']:
        assert citation.get(field), 'The shared citation contains every required citation field'
    assert re.fullmatch(r'10\.\d{4,9}/\S+', str(citation['doi'])), (
        'The shared citation records an identifier in DOI form'
    )
    assert (
        citation.get('type') == 'software' and 'placeholder' not in citation['message'].lower()
    ), 'The published CFF describes software and uses the release citation message'


def test_capture_launcher_forwards_native_contract_without_a_display(tmp_path):
    launcher = SOURCE / 'tools/docs/capture-gui.sh'
    assert launcher.is_file(), (
        'The documentation capture launcher is available from the main source tree'
    )
    executable = tmp_path / 'capture-target'
    executable.write_text(
        '#!/bin/sh\n'
        'printf "%s\\n" "$EDI_CAPTURE_WIDTH" "$EDI_CAPTURE_HEIGHT" "$@" '
        '> "$ONBOARDING_LAUNCH_RECEIPT"\n'
        'mkdir -p "$2"\n'
        'printf \'{"captured":true}\\n\' > "$2/manifest.json"\n',
        newline='\n',
    )
    executable.chmod(0o755)
    receipt = tmp_path / 'receipt.txt'
    output = tmp_path / 'bundle with spaces'
    script = tmp_path / 'walkthrough with spaces.js'
    run = subprocess.run(
        [environment_bash(), str(launcher), str(output), '--docs-script', str(script)],
        cwd=tmp_path,
        env={
            **os.environ,
            'EDI_DOCS_APP': str(executable),
            'QT_QPA_PLATFORM': 'offscreen',
            'ONBOARDING_LAUNCH_RECEIPT': str(receipt),
        },
        capture_output=True,
        text=True,
        check=False,
        timeout=10,
    )
    assert run.returncode == 0, (
        'The launcher runs the injected native executable without a display: ' + run.stderr
    )
    received = receipt.read_text().splitlines()
    assert received[:3] == ['1480', '800', '--docs-capture'] and received[4:] == [
        '--docs-script',
        str(script),
    ], 'The launcher preserves preview dimensions and the walkthrough argument boundaries'
    stage = Path(received[3])
    assert stage.is_absolute() and stage.name == 'bundle' and not stage.exists(), (
        'The app captures in a private staging bundle that the launcher removes'
    )
    assert json.loads((output / 'manifest.json').read_text()) == {'captured': True}, (
        'The launcher publishes the staged receipt to the requested output directory'
    )


def test_capture_launcher_refuses_missing_app_and_missing_destination(tmp_path):
    launcher = SOURCE / 'tools/docs/capture-gui.sh'
    assert launcher.is_file(), 'The capture refusal gate requires the main-tree capture launcher'
    for arguments in [[], [str(tmp_path / 'output')]]:
        run = subprocess.run(
            [environment_bash(), str(launcher), *arguments],
            env={**os.environ, 'EDI_DOCS_APP': str(tmp_path / 'no-such-app')},
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
        assert run.returncode != 0, (
            'The capture launcher rejects absent required input or an absent app'
        )


def test_tutorial_scripts_declare_isolated_project_lifecycle():
    manifest = SOURCE / 'app/tutorials/manifest.json'
    assert manifest.is_file(), (
        'The numbered lessons and the three tours share a declarative manifest'
    )
    tutorials = json.loads(manifest.read_text())['tutorials']
    expected = json.loads((ROOT / 'tests/fixtures/tutorial_cases/app-tutorials.json').read_text())[
        'required'
    ]
    assert len(tutorials) == len(expected) and {item['id'] for item in tutorials} == set(
        expected
    ), 'The built-in catalogue contains exactly the approved tours and numbered lessons'
    for tutorial in tutorials:
        steps = tutorial.get('steps')
        if steps is None:
            pages = json.loads((manifest.parent / tutorial['tour']).read_text())['pages']
            steps = [step for page in pages for step in page['steps']]
        assert steps, 'Every built-in tutorial contains written steps'
        for step in steps:
            assert isinstance(step.get('text'), str) and step['text'].strip(), (
                'Each built-in tutorial card has a visible written instruction'
            )
            assert isinstance(step.get('target'), str), 'A card declares its GUI target field'
        if tutorial['id'] == 'tour-preferences':
            assert tutorial['start'] == tutorial['project'] == 'none', (
                'The Preferences tour never opens a project'
            )
            assert tutorial['completion'] == [], (
                'The Preferences tour has no scientific project completion action'
            )
            assert isinstance(tutorial['stop'], str) and not tutorial['stop'], (
                'The Preferences tour has no project restoration action when stopped'
            )
            continue
        assert tutorial['project'] == 'temporary', 'Each scientific exercise uses its own project'
        assert tutorial['stop'] == 'restore-user-project', (
            'Stopping any tutorial restores the user project'
        )
        if tutorial['id'] in {'interface', 'tour-sidebar'}:
            assert tutorial['start'] == 'example:pd-neut-cwl_lbco-hrpt', (
                'Both workflow tours open the LBCO example in a temporary project'
            )
            continue
        assert tutorial['completion'] == ['keep', 'discard'], (
            'A completed scientific tutorial offers Keep this project and Discard'
        )
        assert tutorial['stop'] == 'restore-user-project', (
            'Stopping a scientific tutorial returns to the user project'
        )
