"""Reproduce the LMO amplitude-only FullProf comparison from its frozen fixed run."""

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

STEM = 'LMO_Modes_Pnma'
DATA = 'lamn_3t2.dat'
START_SCALE = 0.8


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def refit_control(control):
    lines = control.splitlines()

    def after(marker):
        return next(i + 1 for i, line in enumerate(lines) if line.startswith(marker))

    def columns(index, edits):
        values = lines[index].split()
        for column, value in edits.items():
            values[column] = str(value)
        lines[index] = ' '.join(values)

    columns(after('!NCY'), {0: 20})
    index = next(i for i, line in enumerate(lines) if '!Number of parameters' in line)
    lines[index] = '       7    !Number of refined parameters'
    columns(after('!  Zero'), {1: 0})
    index = after('!   Background')
    lines[index + 1] = '0 0 0 0 0 0'
    index = after('!Atom')
    for atom in range(4):
        lines[index + atom * 2 + 1] = '0 0 0 0 0'
    index = after('A_MODES')
    for mode in range(7):
        label, value, _ = lines[index + mode].split()
        lines[index + mode] = f'{label} {float(value) * START_SCALE:.8f} {(mode + 1) * 10 + 1}.0'
    for prefix in ('!  Scale ', '!       U ', '!     a ', '!  Pref1 '):
        index = after(prefix) + 1
        lines[index] = ' '.join('0' for _ in lines[index].split())
    index = after('!  h   k   l')
    for offset in range(2):
        columns(index + offset, {5: 0, 7: 0, 9: 0, 11: 0, 13: 0})
    return '\n'.join(lines) + '\n'


def capture(source, output, binary):
    fixed_manifest = json.loads((source / 'manifest.json').read_text())
    for name, sha256 in fixed_manifest['files'].items():
        if digest(source / name) != sha256:
            message = f'Fixed FullProf source changed: {name}'
            raise ValueError(message)
    output.mkdir(parents=True, exist_ok=False)
    for name in (DATA, f'{STEM}.prf'):
        shutil.copyfile(source / name, output / name)
    control = (source / f'{STEM}.pcr').read_text()
    # FullProf ignores the comment. The original published control uses this spelling.
    (output / 'fixed.pcr').write_text(
        control.replace('!Number of parameters', '!Number of refined parameters')
    )
    fit_control = refit_control(control)
    (output / 'fit.pcr').write_text(fit_control)
    with tempfile.TemporaryDirectory() as work:
        scratch = Path(work)
        shutil.copyfile(source / DATA, scratch / DATA)
        (scratch / f'{STEM}.pcr').write_text(fit_control)
        result = subprocess.run(
            [str(binary.resolve())],
            cwd=scratch,
            input=f'{STEM}\nlamn_3t2\n\n',
            text=True,
            capture_output=True,
            timeout=25,
            check=True,
        )
        summary = (scratch / f'{STEM}.sum').read_text()
    counts = re.findall(r'No. of fitted parameters:\s*(\d+)', summary)
    if counts != ['7']:
        message = 'FullProf must report the seven varied symmetry amplitudes'
        raise ValueError(message)
    (output / 'fit.sum').write_text(summary)
    manifest = {
        'source': 'FullProf Suite Examples/LMO_Modes_Pnma.pcr',
        'original_control_sha256': fixed_manifest['original_control_sha256'],
        'fixed_control_sha256': fixed_manifest['files'][f'{STEM}.pcr'],
        'version': re.search(r'Version ([^)]+)', result.stdout).group(1).strip(),
        'executable_sha256': digest(binary),
        'command': "printf 'LMO_Modes_Pnma\\nlamn_3t2\\n\\n' | fp2k",
        'fit': 'Only A_MODES varied. Every amplitude starts at 80% of the fixed capture.',
        'files': {path.name: digest(path) for path in sorted(output.iterdir())},
    }
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fixed-capture', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--fp2k', required=True, type=Path)
    args = parser.parse_args()
    capture(args.fixed_capture, args.output, args.fp2k)
