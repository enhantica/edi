"""Run fixed-parameter FullProf size and strain patterns from source PCR files."""

from __future__ import annotations

import argparse
import gzip
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))

from tests.fixtures.metadata_transition.shared_taurine import digest

ROOT = Path(__file__).resolve().parents[3]
BASE = ROOT / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic'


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


# FullProf Manual, Powder Data, LINE 36. 18 is the PbSO4/LaMnO3 control.
# All other selectors get an admissible cell and general atomic position.
HARMONICS = {
    15: ('P 2/m', (5.6, 6.1, 7.3, 90, 104, 90), ('Y00 Y22+ Y22- Y20 Y44+ Y44-', 'Y42+ Y42- Y40')),
    16: ('P -3 m 1', (5.6, 5.6, 7.3, 90, 90, 120), ('Y00 Y20 Y40 Y43- Y60 Y63-', 'Y66+')),
    17: ('P a -3', (5.6, 5.6, 5.6, 90, 90, 90), ('K00 K41 K61 K62 K81',)),
    19: ('P 6/m', (5.6, 5.6, 7.3, 90, 90, 120), ('Y00 Y20 Y40 Y60 Y66+ Y66-',)),
    20: ('P -3', (5.6, 5.6, 7.3, 90, 90, 120), ('Y00 Y20 Y40 Y43- Y43+',)),
    21: ('P 4/m', (5.6, 5.6, 7.3, 90, 90, 90), ('Y00 Y20 Y40 Y44+ Y44- Y60', 'Y64+ Y64-')),
    22: ('P -1', (5.6, 6.1, 7.3, 84, 104, 93), ('Y00 Y20 Y21+ Y21- Y22+ Y22-',)),
}


def one_atom_cell(lines, group, cell):
    symmetry = next(i for i, line in enumerate(lines) if '<--Space group symbol' in line)
    lines[symmetry] = f'{group}   <--Space group symbol'
    lines[indexed_line(lines, '!     a          b')] = ' '.join(map(str, cell))
    set_field(lines, '!Nat Dis Ang ', 0, 1)
    first = indexed_line(lines, '!Atom ')
    end = next(i for i in range(first, len(lines)) if lines[i].startswith('!-------> Profile'))
    lines[first:end] = [
        'La LA 0.173 0.231 0.317 0.45 1.0 0 0 0 0',
        '0 0 0 0 0',
    ]


def harmonic_case(base, mode, selector):
    lines = base.copy()
    group, cell, terms = HARMONICS[selector]
    one_atom_cell(lines, group, cell)
    set_field(lines, '!     Sig-2 ' if mode == 'tof' else '!       U ', -1, selector)
    start = indexed_line(lines, '!   Y00 ' if mode == 'tof' else '! Y00 ') - 1
    end = indexed_line(lines, '!  2Th1/TOF1 ') - 1

    # Positive isotropic breadth plus all the allowed anisotropic terms.
    # The monoclinic B8 witness isolates Y22+ so a mistaken frame cannot be
    # concealed by another harmonic.
    def amplitude(label, index):
        if label in {'Y00', 'K00'}:
            return 0.62 if mode == 'tof' else 4.8
        if selector == 15:
            return 0.16 if label == 'Y22+' else 0
        return (-1) ** index * 0.06

    block = []
    for row in terms:
        labels = row.split()
        block.extend([
            '! ' + row,
            ' '.join(str(amplitude(label, index)) for index, label in enumerate(labels)),
            ' '.join('0' for _ in labels),
        ])
    lines[start:end] = block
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
        'fp2k': binary.name,  # the sha256 below names the binary; no local path
        'fp2k_sha256': digest(binary.read_bytes()),
        'stdin': stdin,
        'inputs': {path.name: digest(path.read_bytes()) for path in (pcr, dat, irf) if path},
        'prf_sha256': digest(raw_profile),
        'profile_sha256': digest(table),
    }


def tof_models(binary, output, examples):
    positive = (examples / 'lamn_pol_size.pcr').read_text(encoding='latin-1').splitlines()
    set_field(positive, '!   Y00 ', 0, 0.62)
    set_field(positive, '!      S_400 ', 0, 0.025)
    # ADR-0096 excludes TOF extinction; retain the published TOF instrument.
    set_field(positive, '!  Scale       Extinc', 1, 0)
    set_field(positive, '!  Scale       Extinc', 1, 0, row_offset=1)
    for name in (
        'lamn_pol_positive',
        'tof_harmonic',
        'tof_platelet',
        'tof_needle',
        'tof_quadratic',
        'tof_stephens',
    ):
        lines = positive.copy()
        lines[2] = f'! Files => DAT-file: lamn_pol.dat, PCR-file: {name}'
        if name != 'lamn_pol_positive':
            # Leave data on both sides of the comparison band so a masked
            # terminal channel in the forward run cannot become a target.
            set_field(lines, '! Excluded regions ', 1, '2700.00')
            set_field(lines, '! Excluded regions ', 0, '19100.00', row_offset=1)
            set_field(lines, '!  2Th1/TOF1 ', 0, '2700.00')
            set_field(lines, '!  2Th1/TOF1 ', 1, '19100.00')
        has_harmonics = name in {'lamn_pol_positive', 'tof_harmonic'}
        has_stephens = name in {'lamn_pol_positive', 'tof_stephens'}
        if not has_stephens:
            set_field(lines, '!Nat Dis Ang ', 9, 0)
            set_field(lines, '!  Scale ', -1, 0)
            start = indexed_line(lines, '!      S_400 ') - 1
            end = indexed_line(lines, '!  2Th1/TOF1 ') - 1
            del lines[start:end]
        if not has_harmonics:
            set_field(lines, '!     Sig-2 ', -1, 0)
            start = indexed_line(lines, '!   Y00 ') - 1
            del lines[start : start + 3]
            if name in {'tof_platelet', 'tof_needle'}:
                set_field(lines, '!     Sig-2 ', -1, 1 if name == 'tof_platelet' else -1)
                set_field(lines, '!     Sig-2 ', -2, 1.47)
                lines[start:start] = ['0.0000 0.0000 1.0000   Platelet-Needle vector (Size)']
            elif name == 'tof_quadratic':
                set_field(lines, '!Nat Dis Ang ', 9, 2)
                lines[start:start] = [
                    '! SZ1 SZ2 SZ3 SZ4 SZ5 SZ6',
                    '0.65 0.72 0.58 0 0 0',
                    '0 0 0 0 0 0',
                ]
        yield calculate(
            binary,
            output,
            name,
            lines,
            examples / 'lamn_pol.dat',
            examples / 'respol.irf',
        )
        if name == 'tof_harmonic':
            for selector in HARMONICS:
                yield calculate(
                    binary,
                    output,
                    f'tof_harmonic_{selector}',
                    harmonic_case(lines, 'tof', selector),
                    examples / 'lamn_pol.dat',
                    examples / 'respol.irf',
                )
        if name == 'tof_quadratic':
            cross = lines.copy()
            one_atom_cell(cross, 'P -1', (5.6, 6.1, 7.3, 84, 104, 93))
            set_field(cross, '! SZ1 ', 3, 0.18)
            yield calculate(
                binary,
                output,
                'tof_quadratic_cross',
                cross,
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
    records.extend(tof_models(binary, output, args.examples))
    records.extend(
        calculate(binary, output, case, constructed(case), BASE / 'pbso4.dat')
        for case in ('harmonic', 'platelet', 'needle', 'quadratic', 'quadratic_cross', 'stephens')
    )
    records.extend(
        calculate(
            binary,
            output,
            f'harmonic_{selector}',
            harmonic_case(constructed('harmonic'), 'cw', selector),
            BASE / 'pbso4.dat',
        )
        for selector in HARMONICS
    )
    (output / 'fullprof-reference.json').write_text(json.dumps(records, indent=2) + '\n')


if __name__ == '__main__':
    main()
