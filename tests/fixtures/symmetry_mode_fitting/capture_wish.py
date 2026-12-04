"""Capture the shipped WISH mode fit with the independent FullProf executable.

Authoring only; imports no product. The original control remains byte for byte.
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import tarfile
from pathlib import Path

NAMES = (
    'Ho2BaCuO5_1p5K_modes.pcr',
    '44565-2_9raw.gss',
    '44565-3_8raw.gss',
    '44565-4_7raw.gss',
    '44565-5_6raw.gss',
    'TOF_irf_LookUpTable.irf',
    'TOF_irf_ShapePar.irf',
)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def frozen_control(root):
    lines = (root / 'fit/wish.pcr').read_text().splitlines()
    count = 0
    for i, line in enumerate(tuple(lines)):
        if line.startswith('!Nph Dum'):
            row = lines[i + 1].split()
            row[-1] = '0'
            lines[i + 1] = ' '.join(row)
        if '!Number of' in line:
            lines[i] = '0 !Number of varied parameters'
            count += 1
        if line.startswith('!NCY'):
            row = lines[i + 1].split()
            row[0] = '0'
            lines[i + 1] = ' '.join(row)
        if line.startswith('!Ipr Ppl Ioc'):
            for offset in range(1, 5):
                row = lines[i + offset].split('!')[0].split()
                row[0], row[6], row[8], row[10] = '1', '3', '5', '0'
                lines[i + offset] = ' '.join(row)
    if count != 1:
        message = 'The fixed control must replace exactly one parameter count'
        raise ValueError(message)
    return '\n'.join(lines) + '\n'


def fixed_capture(root, suite):
    """Freeze the fitted control and suppress the crashing post-fit analysis."""
    work = root / 'fixed'
    work.mkdir(exist_ok=False)
    for name in NAMES[1:]:
        shutil.copyfile(root / 'source' / name, work / name)
    control = frozen_control(root)
    (work / 'input.pcr').write_text(control)
    (work / 'wish.pcr').write_text(control)
    result = subprocess.run(
        [str((suite / 'fp2k').resolve())],
        input='wish\n\n',
        text=True,
        cwd=work,
        env={**os.environ, 'FULLPROF': str(suite.resolve()), 'PWD': str(work)},
        capture_output=True,
        check=False,
        timeout=600,
    )
    (work / 'capture.log').write_text(result.stdout + result.stderr)
    summary = (work / 'wish.sum').read_text()
    counts = re.findall(r'No. of fitted parameters:\s*(\d+)', summary)
    if not counts or any(int(v) for v in counts):
        message = 'The fixed FullProf capture must vary no parameters'
        raise ValueError(message)
    profiles = sorted(work.glob('wish_*.plt'))
    if len(profiles) != 4:
        message = 'The fixed FullProf capture must finish all four calculated PLT outputs'
        raise ValueError(message)
    for name in NAMES[1:]:
        (work / name).unlink()
    manifest = json.loads((root / 'manifest.json').read_text())
    manifest['fixed_capture'] = {
        'command': "printf 'wish\\n\\n' | fp2k",
        'exit_code': result.returncode,
        'parameters': 0,
        'control_changes': [
            'Use fit/wish.pcr, the fitted output.',
            'Set Aut=0, NCY=0 and the parameter count to zero.',
            'Set Ipr=1, Prf=3, Hkl=5 and Ana=0 for all four banks.',
        ],
    }
    manifest['files'] = {
        str(p.relative_to(root)): digest(p)
        for p in sorted(root.rglob('*'))
        if p.is_file() and p.name != 'manifest.json'
    }
    (root / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print('Fixed FullProf profiles complete', flush=True)


def extract_sources(archive, source):
    with tarfile.open(archive) as bundle:
        for name in NAMES:
            matches = [m for m in bundle.getmembers() if m.name.endswith('Ho2BaCuO5/TOF/' + name)]
            if len(matches) != 1:
                message = f'The independent archive must contain exactly one {name}'
                raise ValueError(message)
            (source / name).write_bytes(bundle.extractfile(matches[0]).read())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--suite', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    root = args.output.resolve()
    root.mkdir(parents=True, exist_ok=False)
    source = root / 'source'
    source.mkdir()
    archive = args.suite / 'Examples/FP_test.tgz'
    extract_sources(archive, source)
    work = root / 'fit'
    work.mkdir()
    for path in source.iterdir():
        shutil.copyfile(path, work / path.name)
    (work / NAMES[0]).rename(work / 'wish.pcr')
    binary = (args.suite / 'fp2k').resolve()
    completed = subprocess.run(
        [str(binary)],
        input='wish\n\n',
        text=True,
        cwd=work,
        env={**os.environ, 'PWD': str(work), 'FULLPROF': str(args.suite.resolve())},
        capture_output=True,
        check=False,
        timeout=600,
    )
    (work / 'capture.log').write_text(completed.stdout + completed.stderr)
    if not (work / 'wish.sum').is_file():
        message = 'FullProf must produce its independent summary'
        raise RuntimeError(message)
    summary = (work / 'wish.sum').read_text()
    section = summary.split('Amplitudes of magnetic symmetry modes ==>')
    if len(section) != 2:
        message = 'The WISH summary must expose its magnetic mode fit'
        raise ValueError(message)
    modes = re.findall(r'^\s*(A\d+_m\S+)\s+([-+.0-9]+)\s+([-+.0-9]+)', section[1], re.MULTILINE)
    if len(modes) != 18:
        message = 'The WISH capture must contain all eighteen magnetic amplitudes'
        raise ValueError(message)
    profiles = sorted(work.glob('wish_*.plt'))
    if len(profiles) != 4:
        message = 'FullProf must produce the four calculated bank profiles'
        raise ValueError(message)
    expected = {name: {'value': float(value), 'su': float(sigma)} for name, value, sigma in modes}
    (root / 'amplitudes.json').write_text(json.dumps(expected, indent=2) + '\n')
    # These are duplicate input copies. The source directory owns the archive bytes.
    for name in NAMES[1:]:
        (work / name).unlink()
    manifest = {
        'source_url': 'https://www.ill.eu/sites/fullprof/php/downloads.html',
        'archive': 'FullProf Suite Examples/FP_test.tgz',
        'archive_sha256': digest(archive),
        'archive_directory': 'Ho2BaCuO5/TOF/',
        'captured_utc': datetime.datetime.now(datetime.UTC).isoformat(),
        'version': re.search(r'Version ([^)]+)', summary).group(1),
        'executable': str(binary),
        'executable_sha256': digest(binary),
        'command': "printf 'wish\\n\\n' | fp2k",
        'control_changes': ['Rename the original control to wish.pcr; no content changes.'],
        'environment': {'FULLPROF': str(args.suite.resolve())},
        'exit_code': completed.returncode,
        'parameters': int(re.search(r'No. of fitted parameters:\s*(\d+)', summary).group(1)),
        'amplitudes': 'amplitudes.json',
        'files': {
            str(p.relative_to(root)): digest(p) for p in sorted(root.rglob('*')) if p.is_file()
        },
    }
    (root / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps({k: manifest[k] for k in ('version', 'parameters', 'exit_code')}), flush=True)
    print('Independent FullProf capture complete', flush=True)
    fixed_capture(root, args.suite)


if __name__ == '__main__':
    main()
