# SPDX-License-Identifier: BSD-3-Clause
"""pip on the written package index: the newest release by default, an old one by its version.

pip compares plain numbers, so it takes 2026.11.31 for newer than 26.20. The expected versions
follow the release order of ADR-0106 and the rule for yanked files of PEP 592, by hand.
"""

import ensurepip
import hashlib
import importlib.util
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location(
    'render_package_index', ROOT / 'website/render_package_index.py'
)
INDEX = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(INDEX)
# Python's own copy of pip: the environment that runs the release checks has none installed.
PIP = next(Path(ensurepip.__file__).parent.glob('_bundled/pip-*.whl'))
NOTHING = None


def wheel_name(version):
    return f'easydiffraction-{version}-cp312-abi3-linux_x86_64.whl'


def published(folder, version):
    """A small wheel of this version in `folder`, and its release as GitHub lists it."""
    path = folder / f'v{version}' / wheel_name(version)
    path.parent.mkdir(parents=True)
    info = f'easydiffraction-{version}.dist-info'
    with zipfile.ZipFile(path, 'w') as archive:
        archive.writestr(
            f'{info}/METADATA',
            f'Metadata-Version: 2.1\nName: easydiffraction\nVersion: {version}\n',
        )
        archive.writestr(
            f'{info}/WHEEL',
            'Wheel-Version: 1.0\nRoot-Is-Purelib: false\nTag: cp312-abi3-linux_x86_64\n',
        )
        archive.writestr(f'{info}/RECORD', '')
    asset = {
        'name': path.name,
        'state': 'uploaded',
        'browser_download_url': f'{INDEX.RELEASES}/v{version}/{path.name}',
        'digest': 'sha256:' + hashlib.sha256(path.read_bytes()).hexdigest(),
    }
    return {'draft': False, 'tag_name': f'v{version}', 'assets': [asset]}


def written_index(folder, *versions):
    """The index of these releases, its links to GitHub pointed at the local wheels."""
    wheels = folder / 'releases'
    releases = [published(wheels, version) for version in versions]

    def fetch(tag, name, project):
        (project / name).write_bytes((wheels / tag / name).read_bytes())

    INDEX.write_package_index(folder / 'site', [releases], fetch)
    page = folder / 'site/pypi/simple/easydiffraction/index.html'
    text = page.read_text(encoding='utf-8')
    page.write_text(text.replace(INDEX.RELEASES, wheels.as_uri()), encoding='utf-8')
    return page


# pip started once: its start takes far longer than an answer.
ANSWERS = """
import sys
sys.path.insert(0, sys.argv[1])
from pip._internal.cli.main import main
index, taken, *requirements = sys.argv[2:]
for number, requirement in enumerate(requirements):
    main([
        'download', requirement, '--isolated', '--no-deps', '--no-cache-dir',
        '--disable-pip-version-check', '--only-binary', ':all:', '--platform', 'linux_x86_64',
        '--python-version', '3.12', '--abi', 'abi3', '--index-url', index,
        '--dest', f'{taken}/{number}',
    ])
"""


def pip_takes(page, folder, requirements):
    """The version pip downloads from the index for each requirement, or NOTHING."""
    taken = folder / 'taken'
    command = [sys.executable, '-c', ANSWERS, PIP, page.parents[1].as_uri(), taken, *requirements]
    result = subprocess.run(command, capture_output=True, text=True, check=False, timeout=60)
    print(result.stderr)
    versions = {}
    for number, requirement in enumerate(requirements):
        wheels = list((taken / str(number)).glob('*.whl'))
        versions[requirement] = wheels[0].name.split('-')[1] if wheels else NOTHING
        refusal = f'ERROR: No matching distribution found for {requirement}'
        assert bool(wheels) != (refusal in result.stderr.splitlines()), (
            'pip takes a wheel or says that none fits'
        )
    return versions


def test_pip_follows_the_release_order(tmp_path):
    page = written_index(tmp_path, '2026.11.14', '26.20', '2026.11.31', '26.19')
    expected = {
        'easydiffraction': '26.20',
        'easydiffraction>=26.19': '26.20',
        'easydiffraction==26.19': '26.19',
        'easydiffraction==2026.11.14': '2026.11.14',
        'easydiffraction>=2026.11.14': NOTHING,
    }
    assert pip_takes(page, tmp_path, list(expected)) == expected, (
        'pip takes the newest release, and an old one only by its version'
    )


def test_only_releases_pip_would_rank_too_high_are_marked(tmp_path):
    def marked(page):
        lines = page.read_text(encoding='utf-8').splitlines()
        return [line.split('>')[-2].removesuffix('</a') for line in lines if 'data-yanked' in line]

    both = written_index(tmp_path / 'both', '2026.11.14', '2026.11.31', '26.19', '26.20')
    assert marked(both) == [wheel_name('2026.11.14'), wheel_name('2026.11.31')], (
        'only the releases with the old, larger numbers are marked'
    )
    old = written_index(tmp_path / 'old', '2026.11.14', '2026.11.31')
    assert marked(old) == [], 'Among old releases alone pip already finds the newest.'
