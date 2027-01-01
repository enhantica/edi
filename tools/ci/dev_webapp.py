# SPDX-License-Identifier: BSD-3-Clause
"""Assemble the development site, https://enhantica.github.io/edi/, from a stored web app build.

    python3 tools/ci/dev_webapp.py --repo <repo> --artifact <id> --digest sha256:<hex> \
        [--page-files <branch or commit>] --site site

The build goes under webapp/ and a page with its link at the root. With --page-files, the start
page's own files are taken from that branch or commit, so a change of the start page can be tried
without building the app again.
"""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import re
import subprocess
import sys
from html.parser import HTMLParser
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/release'))
from promote import extract  # noqa: E402

ARTIFACT = 'pages-webapp'
WORKFLOW = '.github/workflows/pages.yml'
# The start page's own files, as tools/ci/wasm-pack.sh copies them into the web app.
PAGE_FILES = (
    'app/web/index.html',
    'app/web/intro.js',
    'app/web/intro-words.js',
    'app/web/splash.css',
    'app/web/logo.svg',
    'app/web/logo-dark.svg',
    'app/web/mark.svg',
    'app/web/name.svg',
    'app/web/name-dark.svg',
    'app/web/DecemberHatSvg.js',
    'app/qml/Components/HomeSeasons.js',
    'app/qml/Components/DecemberIntro.js',
    'app/qml/Components/JanuarySnow.js',
    'app/qml/Components/JanuarySnowFrames.js',
)
BUILD_JOB = 'build WebAssembly'


def checked(record: dict, digest: str) -> dict:
    """The run a stored web app comes from; another, expired or changed artifact is refused."""
    run = record.get('workflow_run') or {}
    if record.get('name') != ARTIFACT:
        raise ValueError(f'the artifact is {record.get("name")!r}, not {ARTIFACT}')
    if record.get('expired'):
        raise ValueError('the artifact has expired')
    if not run.get('repository_id') or run['repository_id'] != run.get('head_repository_id'):
        raise ValueError('the artifact was built from a fork')
    if not re.fullmatch(r'sha256:[0-9a-f]{64}', digest) or record.get('digest') != digest:
        raise ValueError(f'the artifact has the digest {record.get("digest")}, not {digest}')
    return run


def built(run: dict, made: dict, jobs: list[dict]) -> None:
    """Refuse a web app that no successful build job of pages.yml made at the artifact's commit."""
    if str(made.get('path', '')).split('@')[0] != WORKFLOW:
        raise ValueError(f'the artifact comes from {made.get("path")}, not from {WORKFLOW}')
    pushed = made.get('event') == 'push' and made.get('head_branch') in {'main', 'dev'}
    if not pushed and not (made.get('event') == 'workflow_dispatch' and made.get('head_branch')):
        raise ValueError(
            'the artifact comes neither from a push to main or dev nor from a start by hand'
        )
    if not any(
        job.get('name') == BUILD_JOB
        and job.get('conclusion') == 'success'
        and job.get('head_sha') == made.get('head_sha') == run.get('head_sha')
        for job in jobs
    ):
        raise ValueError(f'no successful job "{BUILD_JOB}" made the artifact at its commit')


def download(repo: str, artifact: str, digest: str, site: Path) -> dict:
    """Unpack the artifact once its record and its bytes have the digest; returns its run."""
    if not re.fullmatch(r'[0-9]+', artifact):
        raise ValueError('the artifact is named by its number')
    read = ['gh', 'api', f'repos/{repo}/actions/artifacts/{artifact}']
    run = checked(json.loads(subprocess.check_output(read)), digest)
    source = f'repos/{repo}/actions/runs/{run["id"]}'
    made = json.loads(subprocess.check_output(['gh', 'api', source]))
    jobs = json.loads(subprocess.check_output(['gh', 'api', f'{source}/jobs?per_page=100']))
    built(run, made, jobs['jobs'])
    archive = site.with_name(f'{site.name}.zip')
    with archive.open('wb') as stream:
        subprocess.run([*read[:2], f'{read[2]}/zip'], stdout=stream, check=True)
    unpack(archive, digest, site / 'webapp')
    archive.unlink()
    return run


def unpack(archive: Path, digest: str, app: Path) -> None:
    """Unpack the downloaded archive when its bytes are the ones named."""
    with archive.open('rb') as stream:
        if 'sha256:' + hashlib.file_digest(stream, 'sha256').hexdigest() != digest:
            raise ValueError('the downloaded artifact has another digest')
    extract(archive, app)


def commit_of(name: str, root: Path = ROOT) -> str:
    """The commit of a branch of this repository, or a commit that one of its branches holds."""

    def git(*command: str) -> str:
        done = subprocess.run(
            ['git', '-C', str(root), *command], capture_output=True, text=True, check=False
        )
        return done.stdout.strip() if done.returncode == 0 else ''

    if not re.fullmatch(r'[A-Za-z0-9_][\w./-]*', name) or '..' in name:
        raise ValueError(f'{name!r} is no branch or commit')
    if branch := git('rev-parse', '--verify', '--quiet', f'refs/remotes/origin/{name}^{{commit}}'):
        return branch
    if re.fullmatch(r'[0-9a-f]{9,40}', name):
        commit = git('rev-parse', '--verify', '--quiet', f'{name}^{{commit}}')
        if commit and git(
            'for-each-ref', '--contains', commit, '--count=1', 'refs/remotes/origin/'
        ):
            return commit
    raise ValueError(f'no branch of this repository is or holds {name!r}')


def put_page_files(commit: str, app: Path, root: Path = ROOT) -> None:
    """The start page's own files from a commit in place of the build's."""
    for path in PAGE_FILES:
        content = subprocess.check_output(['git', '-C', str(root), 'show', f'{commit}:{path}'])
        (app / Path(path).name).write_bytes(content)


class LocalFiles(HTMLParser):
    """The files of its own site that a page names."""

    def __init__(self) -> None:
        super().__init__()
        self.names: set[str] = set()

    def handle_starttag(self, _tag: str, attrs: list[tuple[str, str | None]]) -> None:
        """Keep each src and href without a host, a query and an anchor."""
        for key, value in attrs:
            name = re.split(r'[?#]', (value or '').strip())[0]
            if (
                key in {'src', 'href'}
                and name
                and not re.match(r'[a-z][a-z0-9+.-]*:|/', name, re.IGNORECASE)
            ):
                self.names.add(name)


def finish(app: Path, commit: str) -> None:
    """Take a release's name out of the build; refuse one that names itself so or cannot start."""
    build = app / 'build.json'
    folders = json.loads(build.read_text(encoding='utf-8'))
    folders.pop('release', None)
    build.write_text(json.dumps(folders, indent=2) + '\n', encoding='utf-8')
    folder = str(folders.get('multithread'))
    page = LocalFiles()
    page.feed((app / 'index.html').read_text(encoding='utf-8'))
    # The page's script loads these three by the folder build.json names.
    loaded = {f'{folder}/{name}' for name in ('qtloader.js', 'edi_app.js', 'edi_app.wasm')}
    if missing := sorted(name for name in page.names | loaded if not (app / name).exists()):
        raise ValueError(f'the start page needs files the site lacks: {", ".join(missing)}')
    # A build between releases shows its commit after the last release (cmake/build_version.cmake).
    shown = rb'(?:\d+(?:\.\d+)+|dev)\+' + commit[:7].encode() + rb'[0-9a-f]*(?:\.dirty)?\0'
    if not re.search(shown, (app / folder / 'edi_app.wasm').read_bytes()):
        raise ValueError(
            f'the app does not show the commit {commit[:7]}: it calls itself a release'
        )


def link_page(run: dict, page_files: str = '', commit: str = '') -> str:
    """The page at the root: what this is, which build it holds, and where the released app is."""
    source = (
        f'branch {html.escape(str(run["head_branch"]))}, commit {html.escape(run["head_sha"])}'
    )
    start = ''
    if commit:
        branch = '' if commit.startswith(page_files) else f'branch {html.escape(page_files)}, '
        start = f'<p>Its start page comes from {branch}commit {commit[:9]}.</p>\n'
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="robots" content="noindex">
<title>EasyDiffraction development build</title>
</head>
<body>
<h1>EasyDiffraction development build</h1>
<p><a href="webapp/">Open the web app</a></p>
<p>This is a build for trials during development, not a release. It was built from {source}.</p>
{start}<p>The released web app is at <a href="https://app.easydiffraction.org/">app.easydiffraction.org</a>.</p>
</body>
</html>
"""


def assemble(given: argparse.Namespace) -> str:
    """Write the site; returns what it was made from."""
    commit = commit_of(given.page_files) if given.page_files else ''
    given.site.mkdir(parents=True)
    run = download(given.repo, given.artifact, given.digest, given.site)
    if commit:
        put_page_files(commit, given.site / 'webapp')
    finish(given.site / 'webapp', run['head_sha'])
    page = link_page(run, given.page_files, commit)
    (given.site / 'index.html').write_text(page, encoding='utf-8')
    start = commit or 'the build'
    return f'web app of {run["head_branch"]} at {run["head_sha"]}, start page of {start}'


def main() -> int:
    """Assemble the site, or say why not."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--repo', required=True)
    parser.add_argument('--artifact', required=True, help='the number of a pages-webapp artifact')
    parser.add_argument('--digest', required=True, help='its digest, sha256:...')
    parser.add_argument('--page-files', default='', help='a branch or commit for the start page')
    parser.add_argument('--site', required=True, type=Path)
    given = parser.parse_args()
    try:
        print(assemble(given))
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print(f'dev-webapp: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
