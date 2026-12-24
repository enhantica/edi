# SPDX-License-Identifier: BSD-3-Clause
"""Where the lessons are read from without a source, and the release check of such addresses."""

import hashlib
import importlib
import json
import re
from http.client import IncompleteRead
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
LESSONS = 'https://easydiffraction.org/tutorials/lessons'  # as the website publishes them


def index_text(title):
    files = [{'path': 'lesson-1.1.py', 'format': 'py'}]
    entry = {'id': 'lesson-1.1', 'kind': 'tutorial', 'name': title, 'files': files}
    return json.dumps({'schema': 'edi-data-index/1', 'entries': [entry]})


@pytest.fixture
def asked(monkeypatch):
    """The web addresses that are read, each answered with an index and never opened."""
    urls = []

    def answer(url, _limit):
        urls.append(url)
        return index_text('From the web').encode()

    monkeypatch.setattr('edi._collection._read_bounded', answer)
    return urls


def test_lessons_are_read_where_the_website_publishes_them(asked, monkeypatch, capsys):
    monkeypatch.delenv('EDI_TUTORIALS', raising=False)
    edi.list_tutorials()
    assert asked == [f'{LESSONS}/index.json'], 'the lessons are read from the website, once'
    assert 'From the web' in capsys.readouterr().out, 'the lessons that were read are listed'


def test_edi_tutorials_overrides_the_built_in_address(asked, monkeypatch):
    monkeypatch.setenv('EDI_TUTORIALS', 'https://example.org/lessons')
    edi.list_tutorials()
    assert asked == ['https://example.org/lessons/index.json'], 'EDI_TUTORIALS is read instead'


@pytest.fixture
def address_check(monkeypatch):
    """The release tool, imported from the checkout the tests run in."""
    monkeypatch.syspath_prepend(str(ROOT / 'tools/release'))
    return importlib.import_module('address_check')


def test_release_check_reads_the_addresses_the_programs_use(address_check):
    collection, lessons = address_check.locations()
    assert collection == list(edi._collection.DEFAULT_SOURCES), (
        'the check asks the collection addresses the package reads, in its order'
    )
    assert lessons == [LESSONS], 'the check asks the address the website serves the lessons at'
    assert lessons == [edi._collection.DEFAULT_TUTORIALS], 'the package reads that address too'


class Hosts:
    """Every address a release is built with, answering as it should until a test changes one."""

    def __init__(self, tool):
        file = {'path': 'a.py', 'bytes': 6, 'sha256': hashlib.sha256(b'lesson').hexdigest()}
        index = {'schema': 'edi-data-index/1', 'entries': [{'id': 'a', 'files': [file]}]}
        feed = {'schema': 'edi.releases/1', 'releases': [{'version': '26.20'}]}
        self.pages = {}
        for base in [base for group in tool.locations() for base in group]:
            self.pages[f'{base}/index.json'] = (200, '', json.dumps(index).encode())
            self.pages[f'{base}/a.py'] = (200, '', b'lesson')
        for url in tool.feeds():
            self.pages[url] = (200, '', json.dumps(feed).encode())
        self.asked = []

    def get(self, url):
        self.asked.append(url)
        answer = self.pages[url]
        if isinstance(answer, list):  # one answer after the other, the last one for good
            answer = answer.pop(0) if len(answer) > 1 else answer[0]
        if isinstance(answer, Exception):
            raise answer
        return answer


@pytest.fixture
def hosts(address_check):
    return Hosts(address_check)


@pytest.fixture
def run(address_check, hosts, capsys):
    """The check's exit code, its warnings and its refusals, on a clock that never waits."""
    now = [0.0]

    def check(*arguments):
        get = address_check.persistent(
            hosts.get, wait=lambda pause: now.__setitem__(0, now[0] + pause), clock=lambda: now[0]
        )
        code = address_check.main(get, arguments)
        shown = capsys.readouterr()
        warnings = [line for line in shown.out.splitlines() if line.startswith('::warning::')]
        return code, warnings, shown.err.splitlines()

    return check


FIRST = f'{LESSONS}/index.json'
MIRROR = 'https://data.easydiffraction.org/index.json'
FEED_MIRROR = 'https://enhantica.github.io/edi-download/releases/stable-v2.json'
GONE = (404, '', b'')


def test_release_check_passes_when_every_address_answers(run, hosts):
    assert run() == (0, [], []), 'right answers everywhere pass without a word'
    assert set(hosts.asked) == set(hosts.pages), (
        'every index, one file of each and every feed is read'
    )


@pytest.mark.parametrize('url', [FIRST, MIRROR, FEED_MIRROR])
@pytest.mark.parametrize(
    ('answer', 'said'),
    [
        (GONE, 'answered 404'),
        ((301, 'https://new.example/', b''), 'answered 301, moved to https://new.example/'),
        ((200, '', b'{"schema": "other/1"}'), 'document'),
        ((200, '', b'<html>'), 'is not JSON'),
    ],
    ids=['gone', 'moved', 'other-document', 'page'],
)
def test_wrong_answer_stops_from_a_mirror_too(run, hosts, url, answer, said):
    hosts.pages[url] = answer
    code, warnings, refused = run()
    assert (code, warnings, len(refused)) == (1, [], 1), 'one wrong answer is one refusal'
    assert url in refused[0], 'the refusal names the address'
    assert refused[0].endswith(said), 'the refusal says what was wrong with the answer'
    assert hosts.asked.count(url) == 1, 'a wrong answer is not asked for again'


def test_file_that_is_not_the_recorded_one_stops(run, hosts):
    hosts.pages[f'{LESSONS}/a.py'] = (200, '', b'edited')
    refusal = f'address-check: REFUSED: {LESSONS}/a.py is not the file its index records'
    assert run() == (1, [], [refusal]), 'a file is compared with the digest in its index'


SILENCE = [TimeoutError('timed out'), IncompleteRead(b'{'), (429, '', b''), (500, '', b'')]


@pytest.mark.parametrize('answer', SILENCE, ids=['timeout', 'broken-off', '429', '500'])
@pytest.mark.parametrize('url', [MIRROR, FEED_MIRROR])
def test_mirror_without_an_answer_only_warns(run, hosts, url, answer):
    hosts.pages[url] = answer
    code, warnings, refused = run()
    assert (code, len(warnings), refused) == (0, 1, []), 'a silent mirror does not stop a release'
    assert f'no answer from {url}' in warnings[0], 'the warning names the mirror'
    assert hosts.asked.count(url) > 1, 'a silent mirror is asked again before the warning'


@pytest.mark.parametrize('url', [MIRROR, FEED_MIRROR])
def test_strict_check_fails_on_a_mirror_without_an_answer(run, hosts, url):
    hosts.pages[url] = TimeoutError('timed out')
    refusal = f'address-check: REFUSED: mirror: no answer from {url}: timed out'
    assert run('--strict') == (1, [], [refusal]), 'the strict check refuses a silent mirror'


def test_strict_check_passes_when_every_address_answers(run):
    assert run('--strict') == (0, [], []), 'right answers pass the strict check too'


def test_only_the_nightly_runs_the_strict_check():
    runs = {
        name: re.findall(
            r'run: python tools/release/address_check\.py(.*)',
            (ROOT / f'.github/workflows/{name}.yml').read_text(encoding='utf-8'),
        )
        for name in ('dev-nightly', 'release-plan', 'release-publish')
    }
    assert runs == {'dev-nightly': [' --strict'], 'release-plan': [''], 'release-publish': ['']}, (
        'a silent mirror fails the nightly and never stops a release'
    )


@pytest.mark.parametrize('answer', SILENCE, ids=['timeout', 'broken-off', '429', '500'])
def test_first_address_without_an_answer_stops(run, hosts, answer):
    hosts.pages[FIRST] = answer
    code, warnings, refused = run()
    assert (code, warnings, len(refused)) == (1, [], 1), (
        'users read the first address, so it stops'
    )
    assert f'no answer from {FIRST}' in refused[0], 'the refusal names the address'
    assert hosts.asked.count(FIRST) > 1, 'a silent address is asked again before it stops'


def test_address_that_answers_when_asked_again_passes(run, hosts):
    hosts.pages[FIRST] = [(429, '', b''), (503, '', b''), hosts.pages[FIRST]]
    assert run() == (0, [], []), 'a short outage passes without a warning'
    assert hosts.asked.count(FIRST) == 3, 'asking ends with the first answer'


def test_index_without_sizes_and_digests_stops(run, hosts):
    index = {'schema': 'edi-data-index/1', 'entries': [{'id': 'a', 'files': [{'path': 'a.py'}]}]}
    hosts.pages[FIRST] = (200, '', json.dumps(index).encode())
    refusal = f'address-check: REFUSED: {FIRST} records no size and digest'
    assert run() == (1, [], [refusal]), 'an index that nothing can be checked against is refused'
