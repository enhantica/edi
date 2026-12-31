# SPDX-License-Identifier: BSD-3-Clause
"""Recorded release inputs, with no GitHub or installer network access."""

import datetime
import importlib.util
import subprocess
from pathlib import Path

import pytest

SPEC = importlib.util.spec_from_file_location(
    'release_plan', Path(__file__).resolve().parents[3] / 'tools/release/plan.py'
)
PLAN = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PLAN)
HEAD = 'a' * 40


def request(**changes):
    return {
        'number': 3,
        'title': 'Refine backgrounds in full powder fits',
        'merged_at': '2026-11-04T12:00:00Z',
        'merge_commit_sha': HEAD,
        'labels': [{'name': '[scope] bug'}, {'name': '[interface] desktop'}],
        **changes,
    }


def make_plan(releases=(), today=datetime.date(2026, 11, 5), requests=None):
    return PLAN.release_plan(
        [request()] if requests is None else requests, list(releases), HEAD, {HEAD}, today
    )


@pytest.mark.parametrize(
    ('versions', 'date', 'expected'),
    [
        # 2026 had 16 releases before YY.N, so its counter starts at 17 (edi ADR-0106).
        ([], '2026-11-05', '26.17'),
        (['2026.11.0', '2026.11.9'], '2026-11-05', '26.17'),
        (['26.17'], '2026-12-01', '26.18'),
        (['26.20'], '2027-01-01', '27.1'),
    ],
)
def test_release_calendar(versions, date, expected):
    releases = [{'version': version, 'commit': 'b' * 40} for version in versions]
    assert make_plan(releases, datetime.date.fromisoformat(date))['version'] == expected, (
        'Versions must use the counter of their year.'
    )


def test_retry_on_another_day_reuses_the_published_identity_and_notes():
    original = make_plan()
    assert make_plan([original], datetime.date(2026, 12, 1)) == original, (
        'Retry on another day reuses the published identity and notes.'
    )


def test_labels_group_notes_without_changing_the_version_rule():
    for label in sorted(PLAN.GROUPS.keys() - {'🧹 maintenance'}):
        result = make_plan(requests=[request(labels=[label, '[interface] desktop'])])
        assert result['version'] == '26.17', (
            'Labels group notes without changing the version rule.'
        )
        assert result['notes'][PLAN.GROUPS[label]][0]['title'] == request()['title'], (
            'Labels group notes without changing the version rule.'
        )


def test_maintenance_stays_out_of_notes_alongside_user_changes():
    maintenance = request(
        number=4, title='Update build tooling', labels=['🧹 maintenance', '[interface] desktop']
    )
    assert make_plan(requests=[request(), maintenance]) == make_plan(), (
        'Maintenance must leave the user-facing notes and release identity unchanged.'
    )
    with pytest.raises(ValueError, match='No user-facing merged changes'):
        make_plan(requests=[maintenance])


def test_release_lists_only_the_notes_file_once_when_dev_was_merged_twice():
    notes = (
        '## 🐞 Fixed\n\n'
        '- A field shows one help pop-up. `desktop` <!-- interfaces: desktop -->\n'
        '- Stop keeps its icon ([#7](https://github.com/enhantica/edi/pull/7)) `desktop` '
        '<!-- interfaces: desktop -->\n'
    )
    first, last = (
        request(number=number, title='Release from dev', merge_commit_sha=sha, head={'ref': 'dev'})
        for number, sha in ((4, 'c' * 40), (9, HEAD))
    )
    plan = PLAN.release_plan(
        [last, request(), first],
        [],
        HEAD,
        {HEAD, 'c' * 40},
        datetime.date(2026, 11, 5),
        next_notes=notes,
    )
    entries = [entry for group in plan['notes'].values() for entry in group]
    assert [(entry['title'], entry['pull_request']) for entry in entries] == [
        ('A field shows one help pop-up.', 9),
        ('Stop keeps its icon', 7),
    ], 'Two dev merges must list the notes file once and omit standalone pull request titles.'


@pytest.mark.parametrize(
    'changes',
    [{'merged_at': None}, {'merge_commit_sha': 'c' * 40}, {'labels': ['🚀 release']}],
)
def test_unmerged_unincluded_and_bot_requests_are_not_release_changes(changes):
    with pytest.raises(ValueError, match='No user-facing merged changes'):
        make_plan(requests=[request(**changes)])


@pytest.mark.parametrize('title', ['fix: refine backgrounds', '', 'First\nSecond'])
def test_internal_or_unusable_titles_must_be_rewritten_before_release(title):
    with pytest.raises(ValueError, match=r'title|line|outcome'):
        make_plan(requests=[request(title=title)])


def test_skipped_versions_are_all_included_in_whats_new():
    releases = [
        {'version': version}
        for version in ['2026.11.0', '2026.11.2', '2026.11.9', '2026.11.10', '2026.12.0']
    ]
    assert [
        release['version'] for release in PLAN.notes_since(releases, '2026.11.0', '2026.11.10')
    ] == ['2026.11.10', '2026.11.9', '2026.11.2'], (
        'Skipped versions are all included in whats new.'
    )


def test_calendar_regression_and_duplicate_published_identity_fail_closed():
    with pytest.raises(ValueError, match='backwards'):
        make_plan([{'version': '2027.01.0', 'commit': 'b' * 40}])
    original = make_plan()
    with pytest.raises(ValueError, match='unique'):
        make_plan([original, original])


@pytest.mark.parametrize('version', ['2026.11.0', '2026.11.10', '2027.01.0'])
def test_cmake_embeds_the_selected_calendar_identity(tmp_path, version):
    output = tmp_path / 'version.cpp'
    subprocess.run(
        [
            'cmake',
            f'-DSOURCE_DIR={tmp_path}',
            f'-DOUT={output}',
            f'-DRELEASE_VERSION={version}',
            '-P',
            str(Path(__file__).resolve().parents[3] / 'cmake/build_version.cmake'),
        ],
        check=True,
    )
    assert 'return "' + version + '";' in output.read_text(), (
        'Cmake embeds the selected calendar identity.'
    )


@pytest.mark.parametrize(
    'version', ['2026.13.0', '2026.1.0', '2026.11.01', '0000.11.0', 'bad"version']
)
def test_invalid_release_identity_cannot_generate_cpp(tmp_path, version):
    output = tmp_path / 'version.cpp'
    result = subprocess.run(
        [
            'cmake',
            f'-DSOURCE_DIR={tmp_path}',
            f'-DOUT={output}',
            f'-DRELEASE_VERSION={version}',
            '-P',
            str(Path(__file__).resolve().parents[3] / 'cmake/build_version.cmake'),
        ],
        capture_output=True,
        text=True,
        check=False,
    )
    assert result.returncode != 0, 'Invalid release identity cannot generate C++.'
    assert not output.exists(), 'Invalid release identity cannot generate C++.'


def test_persisted_history_validates_note_groups_dates_and_identities():
    release = make_plan()
    history = {'schema': 'edi.releases/1', 'baseline_commit': 'b' * 40, 'releases': [release]}
    PLAN.validate_history(history)
    for changed in [
        {**release, 'date': '2026-02-31'},
        {**release, 'commit': 'unknown'},
        {**release, 'notes': {'Fixed': []}},
    ]:
        with pytest.raises(ValueError, match=r'date|format|identities|groups'):
            PLAN.validate_history({**history, 'releases': [changed]})
