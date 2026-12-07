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
import tempfile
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


def one_pattern(control, pattern):
    """Select one pattern from this frozen WISH control, with both phases."""
    lines = control.splitlines(keepends=True)
    for heading in ('!Job Npr', '!File names of data(patterns)', '!Ipr Ppl Ioc'):
        start = next(i for i, line in enumerate(lines) if line.startswith(heading))
        rows = lines[start + 1 : start + 1 + 4]
        lines[start + 1 : start + 1 + 4] = [rows[pattern - 1]]
    control = ''.join(lines)

    def choose(match):
        return match[0] if int(match[1]) == pattern else ''

    for marker, rows in (
        (r'  Bkpos.*Pattern#', 1),
        (r'    TOF-min.*Patt#:', 1),
        (r'    Zero.*Patt#', 1),
        (r'Irf Npr.*Pattern#', 3),
        (r'  Data for PHASE.*Pattern#', 0),
    ):
        control = re.sub(
            rf'(?m)^!{marker} +([1-4])[^\n]*\n(?:[^\n]*\n){{{rows}}}', choose, control
        )

    control = re.sub(
        r'(?ms)^!2Theta/TOF/E\(Kev\) +Background +for Pattern# +([1-4])\n.*?'
        r'(?=^!2Theta/TOF/E\(Kev\)|^0 !Number of varied parameters)',
        choose,
        control,
    )
    control = re.sub(
        r'(?ms)^!-------> Profile Parameters for Pattern # +([1-4])  ----> Phase # +[12]\n.*?'
        r'(?=^!-------> Profile Parameters|^!-{8,}|^!  2Th1/TOF1)',
        choose,
        control,
    )
    control = re.sub(
        r'(?m)^DLIM.*$', lambda match: f'DLIM 1 {match[0].split()[pattern * 3 - 1]}', control
    )
    control = re.sub(r'(?m)^NPATT.*$', 'NPATT 1 1', control)
    control = re.sub(r'(?m)^W_PAT.*$', 'W_PAT 1.000', control)
    control = re.sub(
        r'(?m)^!Contributions \(0/1\) of this phase to the  4 patterns\n +1 1 1 1$',
        '!Contributions (0/1) of this phase to the  1 patterns\n 1',
        control,
    )
    control = re.sub(r'(?m)^(![^\n]*?(?:Pattern ?#|Patt#):? +)[1-4]\b', r'\g<1>1', control)
    return re.sub(r'(?m)^(!  2Th1/TOF1[^\n]*\n[^\n]* +)[1-4]$', r'\g<1>1', control)


def bank_capture_control(frozen, pattern):
    control = one_pattern(frozen, pattern)
    if pattern != 2:
        return control

    # FullProf matches this width increment to the literal index it lists for WISH bank 4.
    control, count = re.subn(
        r'(?m)^([ \t]+1[ \t]+-1[ \t]+)-1([ \t]+0[ \t]+30120\.656\b)',
        r'\g<1>1\2',
        control,
    )
    if count != 1:
        msg = 'Expected one bank 4 width increment on the alternate reflection index'
        raise ValueError(msg)
    return control


def capture_bank(root, output, suite, pattern):
    profile = output / f'wish_0{pattern}.plt'
    with tempfile.TemporaryDirectory(prefix='wish-', dir=output.parent) as temp:
        work = Path(temp)
        bank_control = bank_capture_control((root / 'fixed/input.pcr').read_text(), pattern)
        source_name = next(line for line in bank_control.splitlines() if line in NAMES[1:5])
        companions = (source_name, *NAMES[-2:])
        for name in companions:
            shutil.copyfile(root / 'source' / name, work / name)
        control = work / 'wish.pcr'
        control.write_text(bank_control)
        input_sha256 = digest(control)
        result = subprocess.run(
            [str(suite / 'fp2k')],
            input='wish\n\n',
            text=True,
            cwd=work,
            env={**os.environ, 'FULLPROF': str(suite), 'PWD': str(work)},
            capture_output=True,
            check=False,
            timeout=600,
        )
        version = re.search(r'Version ([^)]+)', result.stdout)
        counts = re.findall(r'No. of fitted parameters:\s*(\d+)', (work / 'wish.sum').read_text())
        capture = work / 'wish_01.plt'
        if (
            version is None
            or 'Normal end, final calculations and writing' not in result.stdout
            or not counts
            or any(int(value) for value in counts)
            or not capture.is_file()
        ):
            msg = f'FullProf did not finish pattern {pattern} at fixed parameters'
            raise ValueError(msg)
        shutil.copyfile(capture, profile)
        receipt = {
            'pattern': pattern,
            'input_sha256': input_sha256,
            'companions': {name: digest(work / name) for name in companions},
            'exit_code': result.returncode,
            'profile': profile.name,
            'profile_sha256': digest(profile),
        }
        if pattern == 2:
            receipt['control_change'] = 'Use (1 -1 1) for the (1 -1 -1) width row.'
        return version[1], receipt


def capture_bank_profiles(root, output, suite):
    """Run each WISH bank alone so FullProf uses its own absorption angle."""
    control = root / 'fixed/input.pcr'
    suite = suite.resolve()
    binary = (suite / 'fp2k').resolve()
    output.mkdir(parents=True, exist_ok=False)
    profiles = []
    executed_versions = set()
    for pattern in range(1, 5):
        version, profile = capture_bank(root, output, suite, pattern)
        executed_versions.add(version)
        profiles.append(profile)
    if len(executed_versions) != 1:
        msg = 'The WISH bank captures disagree on the FullProf version'
        raise ValueError(msg)
    manifest = {
        'captured_utc': datetime.datetime.now(datetime.UTC).isoformat(),
        'version': executed_versions.pop(),
        'executable': '$FULLPROF/fp2k',
        'executable_sha256': digest(binary),
        'command': "printf 'wish\\n\\n' | fp2k",
        'environment': ['FULLPROF'],
        'frozen_control_sha256': digest(control),
        'parameters': 0,
        'profiles': profiles,
    }
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--suite', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--per-bank-from', type=Path, help='Use an existing frozen WISH fixture')
    args = parser.parse_args()
    if args.per_bank_from is not None:
        capture_bank_profiles(args.per_bank_from.resolve(), args.output.resolve(), args.suite)
        return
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
        'executable': '$FULLPROF/fp2k',
        'executable_sha256': digest(binary),
        'command': "printf 'wish\\n\\n' | fp2k",
        'control_changes': ['Rename the original control to wish.pcr; no content changes.'],
        'environment': ['FULLPROF'],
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
    capture_bank_profiles(root, root / 'fixed-per-bank', args.suite)


if __name__ == '__main__':
    main()
