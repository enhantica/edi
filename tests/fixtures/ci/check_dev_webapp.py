# SPDX-License-Identifier: BSD-3-Clause
"""The web app for trials during development: which build it takes and what the site holds."""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import zipfile
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))
import dev_webapp  # noqa: E402

DIGEST = 'sha256:' + 'a' * 64
RUN = {
    'id': 1,
    'repository_id': 7,
    'head_repository_id': 7,
    'head_branch': 'main',
    'head_sha': '9179b52769cf',
}
RECORD = {'name': 'pages-webapp', 'expired': False, 'digest': DIGEST, 'workflow_run': RUN}


@pytest.fixture
def app(tmp_path):
    folder = tmp_path / 'webapp'
    (folder / 'multithread-0a').mkdir(parents=True)
    (folder / 'multithread-0a/edi_app.wasm').write_bytes(b'26.20+9179b52\0')
    for name in ('qtloader.js', 'edi_app.js'):
        (folder / 'multithread-0a' / name).write_text('')
    release = {'version': '26.21', 'commit': '9179b52769cf'}
    (folder / 'build.json').write_text(
        json.dumps({'multithread': 'multithread-0a', 'release': release})
    )
    (folder / 'index.html').write_text('<script src="intro.js"></script>')
    (folder / 'intro.js').write_text('old')
    return folder


@pytest.fixture
def repository(tmp_path):
    """A clone's view: the branch origin/intro, and a commit that no branch holds."""
    root = tmp_path / 'clone'
    root.mkdir()

    def git(*command):
        user = ['-c', 'user.name=x', '-c', 'user.email=x@example.org']
        done = ['git', '-C', str(root), *user, *command]
        return subprocess.check_output(done, text=True, stderr=subprocess.DEVNULL).strip()

    git('init', '-q')
    for path in dev_webapp.PAGE_FILES:
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_text(f'new {path}')
    git('add', '.')
    git('commit', '-q', '-m', 'one')
    held = git('rev-parse', 'HEAD')
    git('commit', '-q', '--allow-empty', '-m', 'two')
    git('update-ref', 'refs/remotes/origin/intro', 'HEAD')
    git('commit', '-q', '--allow-empty', '-m', 'three')
    return root, held, git('rev-parse', 'refs/remotes/origin/intro'), git('rev-parse', 'HEAD')


def test_the_named_build_is_taken():
    assert dev_webapp.checked(RECORD, DIGEST) == RUN


@pytest.mark.parametrize(
    ('change', 'digest'),
    [
        ({'name': 'pages-docs-1'}, DIGEST),
        ({'expired': True}, DIGEST),
        ({'workflow_run': {**RUN, 'head_repository_id': 8}}, DIGEST),
        ({'workflow_run': None}, DIGEST),
        ({}, 'sha256:' + 'b' * 64),
        ({'digest': None}, DIGEST),
        ({'digest': ''}, ''),
    ],
)
def test_another_build_is_refused(change, digest):
    with pytest.raises(ValueError, match='artifact'):
        dev_webapp.checked({**RECORD, **change}, digest)


def test_the_bytes_must_have_the_digest(tmp_path):
    archive = tmp_path / 'app.zip'
    with zipfile.ZipFile(archive, 'w') as made:
        made.writestr('index.html', 'page')
    digest = 'sha256:' + hashlib.sha256(archive.read_bytes()).hexdigest()
    with pytest.raises(ValueError, match='digest'):
        dev_webapp.unpack(archive, DIGEST, tmp_path / 'other')
    assert not (tmp_path / 'other').exists()
    dev_webapp.unpack(archive, digest, tmp_path / 'webapp')
    assert (tmp_path / 'webapp/index.html').read_text() == 'page'


def test_the_start_page_comes_from_a_branch_or_a_commit_it_holds(repository, app):
    root, held, branch, loose = repository
    assert dev_webapp.commit_of('intro', root) == branch
    assert dev_webapp.commit_of(held[:9], root) == held
    for name in (loose, 'none', '--help', 'intro..x', 'HEAD'):
        with pytest.raises(ValueError, match='branch'):
            dev_webapp.commit_of(name, root)
    dev_webapp.put_page_files(branch, app, root)
    assert (app / 'intro.js').read_text() == 'new app/web/intro.js'
    assert (app / 'multithread-0a/edi_app.wasm').read_bytes() == b'26.20+9179b52\0'


MADE = {
    'path': '.github/workflows/pages.yml',
    'event': 'push',
    'head_branch': 'main',
    'head_sha': RUN['head_sha'],
}
JOB = {'name': 'build WebAssembly', 'conclusion': 'success', 'head_sha': RUN['head_sha']}


@pytest.mark.parametrize(
    'change',
    [
        {},
        {'head_branch': 'dev'},
        {'event': 'workflow_dispatch', 'head_branch': 'intro'},
        {'path': '.github/workflows/pages.yml@refs/heads/main'},
    ],
)
def test_a_build_of_the_site_workflow_is_taken(change):
    dev_webapp.built(RUN, {**MADE, **change}, [{'name': 'pin', 'conclusion': 'success'}, JOB])


@pytest.mark.parametrize(
    ('change', 'jobs'),
    [
        ({'path': '.github/workflows/other.yml'}, [JOB]),
        ({'head_branch': 'intro'}, [JOB]),
        ({'event': 'pull_request'}, [JOB]),
        ({'event': 'workflow_dispatch', 'head_branch': None}, [JOB]),
        ({'head_sha': 'f' * 12}, [JOB]),
        ({}, []),
        ({}, [{**JOB, 'conclusion': 'failure'}]),
        ({}, [{**JOB, 'conclusion': None}]),
        ({}, [{**JOB, 'name': 'pin'}]),
        ({}, [{**JOB, 'head_sha': 'f' * 12}]),
    ],
)
def test_a_build_without_its_successful_job_is_refused(change, jobs):
    with pytest.raises(ValueError, match='the artifact'):
        dev_webapp.built(RUN, {**MADE, **change}, jobs)


def test_the_build_names_no_release(app):
    dev_webapp.finish(app, RUN['head_sha'])
    assert json.loads((app / 'build.json').read_text()) == {'multithread': 'multithread-0a'}


@pytest.mark.parametrize('shown', [b'dev+9179b52', b'26.20+9179b52.dirty', b'2026.11.14+9179b527'])
def test_a_build_that_shows_its_commit_is_taken(app, shown):
    (app / 'multithread-0a/edi_app.wasm').write_bytes(b'\0' + shown + b'\0')
    dev_webapp.finish(app, RUN['head_sha'])


@pytest.mark.parametrize('shown', [b'26.21', b'26.20+1234567', b'9179b52769cf'])
def test_a_build_that_calls_itself_a_release_is_refused(app, shown):
    (app / 'multithread-0a/edi_app.wasm').write_bytes(b'\0' + shown + b'\0')
    with pytest.raises(ValueError, match='calls itself a release'):
        dev_webapp.finish(app, RUN['head_sha'])


@pytest.mark.parametrize('name', ['qtloader.js', 'edi_app.js', 'edi_app.wasm'])
def test_an_app_without_a_file_of_its_loader_is_refused(app, name):
    (app / 'multithread-0a' / name).unlink()
    with pytest.raises(ValueError, match=name):
        dev_webapp.finish(app, RUN['head_sha'])


@pytest.mark.parametrize(
    'tag',
    [
        '<script src="more.js"></script>',
        "<script src='more.js'></script>",
        '<script defer src = more.js></script>',
        '<LINK rel="icon" HREF="more.js?v=2">',
        '<a href="./more.js#top">x</a>',
    ],
)
def test_a_start_page_with_a_missing_file_is_refused(app, tag):
    (app / 'index.html').write_text(f'<script src="intro.js"></script>{tag}')
    with pytest.raises(ValueError, match=r'more\.js'):
        dev_webapp.finish(app, RUN['head_sha'])


def test_other_addresses_are_not_the_sites_files(app):
    (app / 'index.html').write_text(
        '<a href="https://x.org/a.js">x</a><img src="data:,"><a href="#top">y</a>'
    )
    dev_webapp.finish(app, RUN['head_sha'])


def test_the_page_files_are_the_ones_the_web_app_is_packed_with():
    packed = (ROOT / 'tools/ci/wasm-pack.sh').read_text(encoding='utf-8')
    for path in dev_webapp.PAGE_FILES:
        assert (ROOT / path).is_file()
        assert path in packed


def test_the_link_page_says_that_it_is_no_release():
    page = dev_webapp.link_page(RUN, 'a<b', 'c' * 40)
    assert 'href="webapp/"' in page
    assert 'not a release' in page
    assert f'commit {RUN["head_sha"]}' in page
    assert 'from branch a&lt;b, commit ccccccccc.' in page
    assert 'from commit ccccccccc.' in dev_webapp.link_page(RUN, 'c' * 9, 'c' * 40)
    assert 'start page' not in dev_webapp.link_page(RUN)


def test_the_workflow_starts_by_hand_and_writes_only_the_page():
    text = (ROOT / '.github/workflows/dev-webapp.yml').read_text(encoding='utf-8')
    workflow = yaml.safe_load(text)
    assert list(workflow[True]) == ['workflow_dispatch']
    assert workflow['permissions'] == {}
    writes = {
        (key, right)
        for key, job in workflow['jobs'].items()
        for right, access in job['permissions'].items()
        if access == 'write'
    }
    assert writes == {('deploy', 'pages'), ('deploy', 'id-token')}
    assert 'secrets.' not in text
    # An input reaches a script through its environment, never as part of its text.
    assert all('${{' not in step.get('run', '') for step in workflow['jobs']['assemble']['steps'])
