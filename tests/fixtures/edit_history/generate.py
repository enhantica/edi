"""Generate offline references with the published v2026.11.30 wheel and CLI."""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from io import BytesIO
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
VERSION = '2026.11.30'
PROJECTS = {
    'editable': 'tests/fixtures/e04_t1/editable-project',
    'joint': 'tests/fixtures/e04_t5/joint',
}
FIT_PROJECT = 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
RELEASED_FIT_PROJECT = 'docs/user/cli/pd-neut-cwl_lbco-hrpt/project'
TIME_FIELDS = re.compile(
    rb'^_metadata\.(?:created|last_modified|timestamp)[ \t]+[^\n]*\n', re.MULTILINE
)
OLD_WAVELENGTH = '_instrument.setup_wavelength 1.494'
NEW_WAVELENGTH = '_instrument.setup_wavelength 1.5'
RELEASE_SAVE = """from importlib.metadata import version
from pathlib import Path
import sys
from easydiffraction import Project

assert version('easydiffraction') == sys.argv[2]
assert Path(sys.modules['edi'].__file__).is_relative_to(Path(sys.argv[3]))
Project.load(sys.argv[1]).save()
"""


def saved_bytes(directory):
    """Fingerprint every project file, projecting only the three timestamp fields."""
    return {
        file.relative_to(directory).as_posix(): hashlib.sha256(
            TIME_FIELDS.sub(b'', file.read_bytes()) if file.suffix == '.edi' else file.read_bytes()
        ).hexdigest()
        for file in sorted(directory.rglob('*'))
        if file.is_file()
    }


def written_fit_parameters(directory):
    values = {}
    for path in sorted((directory / 'structures').glob('*.edi')):
        for line in path.read_text(encoding='utf-8').splitlines():
            match = re.fullmatch(r'(_cell\.\S+)\s+([-\d.]+)(?:\([^)]*\))?', line)
            if match:
                values[f'{path.name}/{match[1]}'] = float(match[2])
    return values


def run_release(release_python_path, release_cli, work):
    env = dict(os.environ, PYTHONPATH=str(release_python_path), PYTHONNOUSERSITE='1')
    env.pop('PYTHONHOME', None)
    reference = {}
    for name, source in PROJECTS.items():
        for state in ('before', 'after'):
            target = work / name / state
            shutil.copytree(ROOT / source, target)
            if state == 'after':
                experiment = target / 'experiments/hrpt.edi'
                text = experiment.read_text(encoding='utf-8')
                if text.count(OLD_WAVELENGTH) != 1:
                    raise ValueError(f'Expected one authored wavelength in {experiment}')
                experiment.write_text(
                    text.replace(OLD_WAVELENGTH, NEW_WAVELENGTH), encoding='utf-8'
                )
            subprocess.run(
                [
                    sys.executable,
                    '-P',
                    '-c',
                    RELEASE_SAVE,
                    str(target),
                    VERSION,
                    str(release_python_path),
                ],
                cwd=work,
                env=env,
                check=True,
                timeout=30,
            )
            experiment = (target / 'experiments/hrpt.edi').read_text(encoding='utf-8')
            wavelength = next(
                line
                for line in experiment.splitlines()
                if line.startswith('_instrument.setup_wavelength ')
            )
            reference.setdefault(name, {})[state] = {
                'bytes': saved_bytes(target),
                'wavelength': wavelength,
            }

    cli_version = subprocess.check_output([release_cli, '--version'], text=True, timeout=10)
    if cli_version.strip() != f'edi {VERSION}':
        raise ValueError(f'Expected edi {VERSION}, found {cli_version.strip()}')
    before = shutil.copytree(ROOT / FIT_PROJECT, work / 'fit-input')
    release_source = work / 'release-source'
    archive = subprocess.check_output(
        ['git', 'archive', f'v{VERSION}', RELEASED_FIT_PROJECT], cwd=ROOT, timeout=15
    )
    with tarfile.open(fileobj=BytesIO(archive)) as tar:
        tar.extractall(release_source, filter='data')
    released_input = release_source / RELEASED_FIT_PROJECT
    if written_fit_parameters(before) != written_fit_parameters(released_input):
        raise ValueError('The release and current fixtures must start with the same cell')
    after = work / 'fit-output'
    subprocess.run(
        [release_cli, 'fit', str(released_input), '--threads', '1', '--output', str(after)],
        cwd=work,
        check=True,
        timeout=45,
    )
    reference['fit'] = {
        'before': written_fit_parameters(before),
        'input': f'v{VERSION}:{RELEASED_FIT_PROJECT}',
        'after': written_fit_parameters(after),
    }
    if not reference['fit']['after'] or reference['fit']['before'] == reference['fit']['after']:
        raise ValueError('The released fit must change the authored structure')
    return {'release': VERSION, **reference}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('release_python_path', type=lambda path: Path(path).resolve())
    parser.add_argument('release_cli', type=lambda path: Path(path).resolve())
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        reference = run_release(args.release_python_path, args.release_cli, Path(work))
    (HERE / 'released.json').write_text(json.dumps(reference, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
