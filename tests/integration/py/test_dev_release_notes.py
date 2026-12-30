# SPDX-License-Identifier: BSD-3-Clause
"""Prepare a release from a local squash of dev and recorded pull requests."""

import datetime
import json
import subprocess
from pathlib import Path
from unittest import mock

import pytest

from tests.fixtures.releases.check_prepare import PLAN, PREPARE

NOTES = (
    '## \u2795 Added\n\n'
    '- Open a saved project directly `desktop` <!-- interfaces: desktop -->\n\n'
    '## 🐞 Fixed\n\n'
    '- Restore the plot after loading a project `web` <!-- interfaces: web -->\n'
)
PLAIN_NOTES = NOTES.replace('\u2795 Added', 'Added').replace('🐞 Fixed', 'Fixed')
PATH = Path('docs/release-notes/next.md')
ROOT = Path(__file__).resolve().parents[3]
TODAY = datetime.date(2026, 12, 2)


def git(root, *args):
    return subprocess.check_output(
        [
            'git',
            '-C',
            str(root),
            '-c',
            'user.name=Release Fixture',
            '-c',
            'user.email=fixture@example.invalid',
            '-c',
            'commit.gpgsign=false',
            *args,
        ],
        text=True,
        timeout=5,
    ).strip()


def test_any_bank_offset_release_note_names_the_users_hold():
    notes = (ROOT / PATH).read_text(encoding='utf-8').splitlines()
    instrument_notes = [line for line in notes if 'Auto fit' in line and 'instrument file' in line]
    offset_notes = [
        line
        for line in notes
        if 'Auto fit' in line
        and ('offset' in line.casefold() or '2θ zero' in line)
        and line not in instrument_notes
    ]
    if offset_notes:
        assert any(
            'always fits the 2θ zero and the time offset' in line for line in offset_notes
        ), 'The release notes must promise to fit both Auto fit bank offsets'
        offset_text = ' '.join(offset_notes)
        hold_reasons = (
            'you fixed it',
            'the data cannot determine it',
            'the fit gets worse with it',
        )
        assert 'holds an offset only' in offset_text and all(
            reason in offset_text for reason in hold_reasons
        ), 'The offset notes give all three reasons for holding an offset'
    if instrument_notes:
        assert len(instrument_notes) == 1 and (
            'with nothing ticked' in instrument_notes[0].casefold()
            and 'except the 2θ zero or the time offset of each bank' in instrument_notes[0]
        ), 'The instrument-file guidance gives the same bank-offset exception with nothing ticked'


def test_auto_fit_diagram_holds_an_offset_at_its_start_value():
    adr = (ROOT / 'docs/dev/adrs/0171-auto-fit.md').read_text(encoding='utf-8')
    end = adr.split('### The end of every run', 1)[1]
    diagram = end.split('```mermaid', 1)[1].split('```', 1)[0]
    assert 'Offsets: at the start value.' in diagram, (
        'The closing diagram keeps a held bank offset at its starting value'
    )


@pytest.mark.parametrize(
    ('committed', 'error'),
    [
        pytest.param(NOTES, None, id='approved-notes'),
        pytest.param(PLAIN_NOTES, None, id='plain-headings'),
        pytest.param('## \u2795 Added\n\n', 'has no notes', id='empty'),
        pytest.param('## Overview\n\n- Unsupported group\n', 'Overview', id='unknown-group'),
        pytest.param(NOTES + '\n## Known issues\n', 'Known issues', id='known-issues'),
        pytest.param(
            '## 🐞 Fixed\n\n- Broken `phone` <!-- interfaces: phone -->\n',
            'known identifiers',
            id='unknown-interface',
        ),
    ],
)
def test_dev_release_uses_only_valid_notes_from_the_landed_commit(tmp_path, committed, error):
    git(tmp_path, 'init', '-qb', 'main')
    git(tmp_path, 'commit', '--allow-empty', '-qm', 'Previous release')
    baseline = git(tmp_path, 'rev-parse', 'HEAD')
    file = tmp_path / PATH
    file.parent.mkdir(parents=True)
    file.write_text(committed, encoding='utf-8')
    git(tmp_path, 'add', str(PATH))
    git(tmp_path, 'commit', '-qm', 'Release 26.19 (#214)')
    head = git(tmp_path, 'rev-parse', 'HEAD')
    file.write_text(NOTES.replace('saved project', 'worktree-only project'), encoding='utf-8')
    request = {
        'number': 214,
        'title': 'Release 26.19',
        'merge_commit_sha': head,
        'merged_at': '2026-12-02T09:00:00Z',
        'head': {'ref': 'dev'},
        'base': {'ref': 'main'},
        'head_ref': 'dev',
        'base_ref': 'main',
        'labels': ['[scope] bug', '[interface] desktop'],
    }
    out = tmp_path / 'plan'
    history = {'schema': 'edi.releases/1', 'baseline_commit': baseline, 'releases': []}
    with (
        mock.patch.object(PREPARE, 'ROOT', tmp_path),
        mock.patch.object(PREPARE, 'published_history', return_value=history),
        mock.patch.object(PREPARE, 'merged_requests', return_value=[request]),
        mock.patch.object(PREPARE, 'reserve_identity', return_value=('2026.12.0', TODAY)),
    ):
        if error:
            with pytest.raises(ValueError, match=error):
                PREPARE.prepare('enhantica/edi', head, out, TODAY)
            assert not out.exists(), 'Invalid committed notes must not produce a release plan'
            return
        PREPARE.prepare('enhantica/edi', head, out, TODAY)

    recorded = json.loads((out / 'release-history.json').read_text(encoding='utf-8'))
    PLAN.validate_history(recorded)
    latest = recorded['releases'][-1]
    additions = [(entry['title'], entry['interfaces']) for entry in latest['notes']['Added']]
    fixes = [(entry['title'], entry['interfaces']) for entry in latest['notes']['Fixed']]
    assert additions == [('Open a saved project directly', ['desktop'])], (
        'Release history must carry the committed Added note and its desktop interface'
    )
    assert fixes == [('Restore the plot after loading a project', ['web'])], (
        'Release history must carry the committed Fixed note and its web interface'
    )
    assert (out / 'notes.md').read_text(encoding='utf-8').strip() == NOTES.strip(), (
        'The GitHub release notes must use emoji headings and preserve the committed entries'
    )
