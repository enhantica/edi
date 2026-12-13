"""Capture both symmetric pseudo-Voigt LMO comparisons in FullProf."""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

STEM = 'LMO_Modes_Pnma'
DATA = 'lamn_3t2.dat'
START_SCALE = 0.7
WEIGHTING = 'Conventional weights: w=1.0/Variance(yobs)'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def symmetric_control(control):
    """Use the same inputs apart from the profile and weighting settings."""
    lines = control.splitlines(keepends=True)
    for header, edits in (
        # In a single-pattern PCR, Dum precedes Iwg in the numeric job row.
        ('!Job Npr', {1: ('7', '5'), 8: ('1', '0')}),
        ('!Nat Dis Ang', {13: ('7', '5')}),
        ('!  Pref1 ', {2: ('0.09393', '0.00000'), 3: ('0.03215', '0.00000')}),
    ):
        index = next(i + 1 for i, line in enumerate(lines) if line.startswith(header))
        columns = list(re.finditer(r'\S+', lines[index]))
        for column, (old, new) in reversed(tuple(edits.items())):
            token = columns[column]
            if token.group() != old:
                message = f'Unexpected {header} column {column}: {token.group()}'
                raise ValueError(message)
            lines[index] = lines[index][: token.start()] + new + lines[index][token.end() :]
    return ''.join(lines)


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


def run_fullprof(binary, output, control):
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        scratch = Path(work)
        shutil.copyfile(output / DATA, scratch / DATA)
        (scratch / f'{STEM}.pcr').write_text(control)
        result = subprocess.run(
            [str(binary)],
            cwd=scratch,
            input=f'{STEM}\nlamn_3t2\n\n',
            env={**os.environ, 'FULLPROF': str(binary.parent)},
            text=True,
            capture_output=True,
            timeout=25,
            check=True,
        )
        version = re.search(r'Version ([^)]+)', result.stdout).group(1).strip()
        profile = (scratch / f'{STEM}.prf').read_bytes()
        summary = (scratch / f'{STEM}.sum').read_text()
        report = (scratch / f'{STEM}.out').read_text()
        weighting = [line.strip() for line in report.splitlines() if WEIGHTING in line]
        if weighting != [f'=> {WEIGHTING}']:
            message = 'FullProf must report conventional observed-variance weighting'
            raise ValueError(message)
    return profile, summary, version, weighting[0]


def capture(source, output, binary):
    fixed_manifest = json.loads((source / 'manifest.json').read_text())
    for name in (DATA, f'{STEM}.pcr'):
        if digest(source / name) != fixed_manifest['files'][name]:
            message = f'Fixed FullProf source changed: {name}'
            raise ValueError(message)
    output.mkdir(parents=True, exist_ok=False)
    shutil.copyfile(source / DATA, output / DATA)
    control = symmetric_control((source / f'{STEM}.pcr').read_text())
    fit_control = refit_control(control)
    # Retain the previous fixed deck's FullProf comment spelling for the edi loader.
    fixed_control = control.replace('!Number of parameters', '!Number of refined parameters')
    (output / 'fixed.pcr').write_text(fixed_control)
    (output / 'fit.pcr').write_text(fit_control)
    profile, fixed_summary, version, fixed_weights = run_fullprof(binary, output, fixed_control)
    _, fit_summary, fit_version, fit_weights = run_fullprof(binary, output, fit_control)
    if version != fit_version or version.split()[0] != '8.50':
        message = f'Both FullProf captures require 8.50: {version}, {fit_version}'
        raise ValueError(message)
    for summary, expected in ((fixed_summary, '0'), (fit_summary, '7')):
        if set(re.findall(r'No. of fitted parameters:\s*(\d+)', summary)) != {expected}:
            message = f'FullProf must report {expected} varied symmetry amplitudes'
            raise ValueError(message)
    (output / f'{STEM}.prf').write_bytes(profile)
    (output / 'fixed.weighting.txt').write_text(f'{fixed_weights}\n')
    (output / 'fit.weighting.txt').write_text(f'{fit_weights}\n')
    summary_lines = [line.rstrip() for line in fit_summary.splitlines()]
    (output / 'fit.sum').write_text('\n'.join(summary_lines) + '\n')
    manifest = {
        'source': 'FullProf Suite Examples/LMO_Modes_Pnma.pcr',
        'original_control_sha256': fixed_manifest['original_control_sha256'],
        'fixed_control_sha256': fixed_manifest['files'][f'{STEM}.pcr'],
        'version': version,
        'executable': '$FULLPROF/fp2k',
        'executable_sha256': digest(binary),
        'command': "printf 'LMO_Modes_Pnma\\nlamn_3t2\\n\\n' | fp2k",
        'environment': ['FULLPROF'],
        'fit': f'Only A_MODES varied. Starts are {START_SCALE:.0%} of the fixed amplitudes.',
        'files': {path.name: digest(path) for path in sorted(output.iterdir())},
    }
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fixed-capture', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--fp2k', required=True, type=Path)
    args = parser.parse_args()
    capture(args.fixed_capture, args.output, args.fp2k.resolve())
