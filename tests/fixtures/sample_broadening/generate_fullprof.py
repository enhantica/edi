"""Run fixed-parameter FullProf size and strain patterns from source PCR files."""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import re
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BASE = ROOT / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic'


def digest(contents):
    return hashlib.sha256(contents).hexdigest()


def indexed_line(lines, prefix):
    return next(i + 1 for i, line in enumerate(lines) if line.startswith(prefix))


def set_field(lines, prefix, column, value, *, row_offset=0):
    index = indexed_line(lines, prefix) + row_offset
    fields = lines[index].split()
    fields[column] = str(value)
    lines[index] = ' '.join(fields)


def forward_only(lines):
    # Aut=1 would infer free parameters from the example even with the declared count set to zero.
    set_field(lines, '!Job Npr Nph ', -1, 0)
    set_field(lines, '!Ipr Ppl Ioc ', 4, 0)
    set_field(lines, '!Ipr Ppl Ioc ', 9, 3)
    count = next(i for i, line in enumerate(lines) if 'Number of refined parameters' in line)
    lines[count] = '       0    !Number of refined parameters'


def constructed(case):
    lines = (BASE / 'pbso4.pcr').read_text(encoding='ascii').splitlines()
    new_block = []
    if case == 'harmonic':
        set_field(lines, '!       U ', -1, 18)
        new_block = [
            '! Y00 Y20 Y22+ Y40 Y42+ Y44+',
            '4.8 0.62 -0.37 0.24 0.10 -0.15',
            '0 0 0 0 0 0',
        ]
    elif case in {'platelet', 'needle'}:
        set_field(lines, '!       U ', -1, 1 if case == 'platelet' else -1)
        set_field(lines, '!       U ', -2, 1.47)
        new_block = ['0.0000 0.0000 1.0000   Platelet-Needle vector (Size)']
    elif case in {'quadratic', 'quadratic_cross'}:
        set_field(lines, '!Nat Dis Ang ', 9, 2)
        coefficients = '2.8 5.2 1.9 0 0 0'
        if case == 'quadratic_cross':
            symmetry = next(i for i, line in enumerate(lines) if '<--Space group symbol' in line)
            lines[symmetry] = 'P -1                     <--Space group symbol'
            set_field(lines, '!     a          b', 4, 101.2)
            coefficients = '2.8 5.2 1.9 1.4 0 0'
        new_block = ['! SZ1 SZ2 SZ3 SZ4 SZ5 SZ6', coefficients, '0 0 0 0 0 0']
    elif case == 'stephens':
        set_field(lines, '!Nat Dis Ang ', 9, 1)
        set_field(lines, '!  Scale ', -1, 3)
        new_block = [
            '! S400 S040 S004 S220 S202 S022',
            '0.115 0.219 0.161 0.042 0.067 0.089',
            '0 0 0 0 0 0',
            '! Lorentzian strain coeff. + code',
            '0.3 0.0',
        ]
    else:
        raise ValueError(f'Unsupported constructed case {case}')
    index = indexed_line(lines, '!  2Th1/TOF1 ') - 1
    lines[index:index] = new_block
    lines[2] = f'! Files => DAT-file: pbso4.dat, PCR-file: {case}'
    return lines


def profile(contents):
    lines = contents.decode('latin-1').splitlines()
    count = int(lines[1].split()[1])
    header = next(i for i, line in enumerate(lines) if 'Yobs' in line and 'Ycal' in line)
    rows = [line.split() for line in lines[header + 1 : header + 1 + count]]
    if len(rows) != count or any(len(row) < 5 for row in rows):
        raise ValueError('The FullProf profile is missing calculated points')
    return ''.join(f'{row[0]}\t{row[2]}\n' for row in rows).encode('ascii')


def calculate(binary, output, case, lines, dat, irf=None):
    run = output / case
    run.mkdir()
    forward_only(lines)
    pcr = run / f'{case}.pcr'
    pcr.write_text('\n'.join(line.rstrip() for line in lines) + '\n', encoding='latin-1')
    shutil.copyfile(dat, run / dat.name)
    if irf is not None:
        shutil.copyfile(irf, run / irf.name)
    stdin = f'{case}\n{dat.stem}\n' + '\n' * 16
    executed = subprocess.run(
        [str(binary)],
        cwd=run,
        input=stdin.encode('ascii'),
        capture_output=True,
        timeout=20,
        check=False,
    )
    (run / 'fp2k.log').write_bytes(executed.stdout + executed.stderr)
    version = re.search(rb'PROGRAM FullProf\.2k \(Version ([^)]+)\)', executed.stdout)
    if version is None or b'Normal end, final calculations and writing' not in executed.stdout:
        raise ValueError(f'{case} did not complete a FullProf calculation')
    raw_profile = (run / f'{case}.prf').read_bytes()
    table = profile(raw_profile)
    (run / 'reference.tsv.gz').write_bytes(gzip.compress(table, mtime=0))
    if case == 'lamn_pol_positive':
        (run / f'{dat.name}.gz').write_bytes(gzip.compress(dat.read_bytes(), mtime=0))
    return {
        'case': case,
        'fullprof_version': version[1].decode('ascii'),
        'fp2k': str(binary),
        'fp2k_sha256': digest(binary.read_bytes()),
        'stdin': stdin,
        'inputs': {path.name: digest(path.read_bytes()) for path in (pcr, dat, irf) if path},
        'prf_sha256': digest(raw_profile),
        'profile_sha256': digest(table),
    }


def calculate_positive_tof(binary, output, examples):
    positive = (examples / 'lamn_pol_size.pcr').read_text(encoding='latin-1').splitlines()
    set_field(positive, '!   Y00 ', 0, 0.62)
    set_field(positive, '!      S_400 ', 0, 0.025)
    # ADR-0096 excludes TOF extinction. Disable its value and code while
    # retaining the published TOF instrument, harmonics and Stephens terms.
    set_field(positive, '!  Scale       Extinc', 1, 0)
    set_field(positive, '!  Scale       Extinc', 1, 0, row_offset=1)
    positive[2] = '! Files => DAT-file: lamn_pol.dat, PCR-file: lamn_pol_positive'
    return calculate(
        binary,
        output,
        'lamn_pol_positive',
        positive,
        examples / 'lamn_pol.dat',
        examples / 'respol.irf',
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fp2k', type=Path)
    parser.add_argument('examples', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    binary = args.fp2k.resolve()
    records = []
    for case, dat, irf in (
        ('lamn_pol_size', 'lamn_pol.dat', 'respol.irf'),
        ('highpress', 'highpress.dat', None),
        ('prba10k', 'prbaco10k.dat', None),
    ):
        lines = (args.examples / f'{case}.pcr').read_text(encoding='latin-1').splitlines()
        records.append(
            calculate(
                binary,
                output,
                case,
                lines,
                args.examples / dat,
                args.examples / irf if irf else None,
            )
        )
    records.append(calculate_positive_tof(binary, output, args.examples))
    records.extend(
        calculate(binary, output, case, constructed(case), BASE / 'pbso4.dat')
        for case in ('harmonic', 'platelet', 'needle', 'quadratic', 'quadratic_cross', 'stephens')
    )
    (output / 'fullprof-reference.json').write_text(json.dumps(records, indent=2) + '\n')


if __name__ == '__main__':
    main()
