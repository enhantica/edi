"""Freeze and independently read the D1B FullProf 8.50 fitted-value references."""

import argparse
import hashlib
import json
import math
import re
from decimal import Decimal
from pathlib import Path

ROOT = Path(__file__).with_name('d1b')
CASES = ('HoBaCuO-HT_y0modes', 'HoBaCuO-LT_y0modes')
ACTIVE_FACTORS = ('Rp', 'Rwp', 'Rexp', 'Chi2')
ALL_INCLUDED = 'RELIABILITY FACTORS WITH ALL NON-EXCLUDED POINTS'
HT_UNRESTRAINED = Path('FullProf-8.50/HoBaCuO-HT_y0modes-unrestrained.out')
HT_MODES = Path('FullProf-8.50/HoBaCuO-HT_y0modes-symmetric-modes.out')
HT_MODE_TARGETS = Path('HoBaCuO-HT_y0modes-unrestrained.tsv')
MODE_HEADING = '=> Amplitudes of magnetic symmetry modes ==>'
HT_SYMMETRIC_CONTROL = Path('Sequential-Modes/HoBaCuO-HT_y0modes-symmetric.pcr')
HT_SYMMETRIC_OUTPUT = Path('FullProf-8.50/HoBaCuO-HT_y0modes-symmetric.out')
HT_SYMMETRIC_ENDPOINT = HT_SYMMETRIC_CONTROL.with_stem(HT_SYMMETRIC_CONTROL.stem + '-final')
HT_SYMMETRIC_PLOT = Path('FullProf-8.50/HoBaCuO-HT_y0modes-symmetric_01.plt')


def half_printed_step(token):
    exponent = Decimal(token).as_tuple().exponent
    return float(Decimal('0.5').scaleb(exponent))


def rows_after(text, heading, count):
    offset = text.index(heading) + len(heading)
    lines = text[offset:].splitlines()
    return [line.split() for line in lines if line.strip()][:count]


def mode_block(control, name, columns):
    lines = control.splitlines()
    index, count = next(
        (i, int(fields[1]))
        for i, line in enumerate(lines)
        if (fields := line.split()) and fields[0] == name
    )
    return [
        fields
        for line in lines[index + 1 :]
        if len(fields := line.split()) == columns and not line.startswith('!')
    ][:count]


def mode_norms(control, output, family):
    """Use FullProf's full spatial orbit and the unstrained reference metric."""
    lengths = next(
        [float(value) for value in line.split()[1:4]]
        for line in control.splitlines()
        if line.startswith('reference_cell ')
    )
    general = re.search(r'General Multiplicitiy:\s+(\d+)', output)
    if general is None:
        msg = 'The FullProf output does not declare the spatial multiplicity'
        raise ValueError(msg)
    multiplicity = int(general[1])
    if family == 'magnetic':
        section = output.split('Effective (unitary) basis vectors', 1)[1]
        section = section.split('Amplitudes of Magnetic Symmetry Modes', 1)[0]
        vectors = [line.split() for line in section.splitlines() if len(line.split()) == 10]
    else:
        vectors = mode_block(control, 'V_MODES', 7)
    squared = {}
    for number, _site, _irrep, *components in vectors:
        if family == 'magnetic':
            cartesian = [float(value) for value in components[-3:]]
        else:
            dx, dy, dz, coefficient = map(float, components)
            cartesian = [
                coefficient * length * delta
                for length, delta in zip(lengths, (dx, dy, dz), strict=True)
            ]
        squared[number] = squared.get(number, 0) + multiplicity * sum(x * x for x in cartesian)
    return {int(number): math.sqrt(norm) for number, norm in squared.items()}


def mode_targets(control, summary, output):
    for family, marker, heading in (
        ('displacive', 'A_MODES', 'Amplitudes of symmetry modes'),
        ('magnetic', 'MA_MODES', 'Amplitudes of magnetic symmetry modes'),
    ):
        scales = mode_norms(control, output, family)
        section = summary.split(heading, 1)[1].split('==>', 2)[1]
        values = re.findall(r'(?m)^\s*(A(\d+)_\S+)\s+([-\d.]+)\s+([\d.]+)', section)
        starts = mode_block(control, marker, 3)
        for (name, number, value, sigma), (start_name, _, code) in zip(
            values, starts, strict=True
        ):
            if name != start_name:
                msg = f'{family} summary mode {name!r} does not match the PCR row {start_name!r}'
                raise ValueError(msg)
            norm = scales[int(number)]
            yield (
                f'{family}.{number}',
                float(value) * norm,
                tolerance(value, sigma) * norm,
                (float(code) != 0),
            )


def tolerance(value, sigma='0'):
    return float(sigma) + half_printed_step(value)


def phase_targets(summary):
    rows = []
    for phase in (1, 2):
        section = summary.split(f'Phase No.  {phase}', 1)[1]
        cell = rows_after(section, 'Cell parameters      :', 6)
        for index, (value, sigma) in enumerate(cell):
            rows.append((f'phase{phase}.cell.{index}', float(value), tolerance(value, sigma)))
        scale = re.search(r'overall scale factor\s*:\s*([\d.E+-]+)\s+([\d.E+-]+)', section)
        if scale is None:
            msg = f'The FullProf summary has no scale for phase {phase}'
            raise ValueError(msg)
        rows.append((f'phase{phase}.scale', float(scale[1]), tolerance(scale[1], scale[2])))
    return rows


def all_included_residual(output):
    section = output.split(ALL_INCLUDED, 1)[1]
    section = section.split('RELIABILITY FACTORS FOR POINTS WITH BRAGG CONTRIBUTIONS', 1)[0]
    dof = re.search(r'N-P\+C:\s*(\d+)', section)
    row = re.search(r'Residual\s+Condition[^\S\n]*\n([^\n]+)', section)
    if dof is None or row is None:
        msg = 'The FullProf output has no all-included residual or degrees of freedom'
        raise ValueError(msg)
    return int(dof[1]), row[1].split()[4]


def ht_symmetric_control(control):
    """Prepare a matched TCH comparison with no axial apertures or linear restraints."""
    for before, after, count in (
        (b'   0   1   6  -4   0   1', b'   0   1   0  -4   0   1', 1),
        (b' 20  0.02  1.00  1.00  1.00  1.00', b'5000  0.02 0.01 0.01 0.01 0.01', 1),
        (b'0.01550  0.00000', b'0.00000  0.00000', 2),
    ):
        if control.count(before) != count:
            msg = 'The HT control does not have the original restraints, cycles and FCJ apertures'
            raise ValueError(msg)
        control = control.replace(before, after)
    start = control.index(b'!  Set of  6 linear restraints:')
    end = control.index(b'!  2Th1/TOF1', start)
    return control[:start] + control[end:]


def symmetric_aperture_rows(output):
    rows = re.findall(
        r'^ *=> Further shape parameters \(S_L and D_L\):[ \t]+([\d.]+)[ \t]+([\d.]+)[ \t]*$',
        output,
        re.MULTILINE,
    )
    if len(rows) != 2 or any(float(cell) != 0 for row in rows for cell in row):
        msg = 'The FullProf output must print both phases with S_L and D_L zero'
        raise ValueError(msg)
    return rows


def ht_unrestrained_chi2(restrained, unrestrained):
    dof, _ = all_included_residual(restrained)
    control_dof, _ = all_included_residual(unrestrained)
    section = unrestrained.split(ALL_INCLUDED, 1)[1]
    factors = re.search(
        r'Conventional Rietveld Rp,Rwp,Re and Chi2:[^\n]*\s(\d+\.\d{3,})\s*$',
        section,
        re.MULTILINE,
    )
    if (
        'Convergence reached at this CYCLE' not in unrestrained
        or factors is None
        or dof <= 0
        or dof != control_dof
    ):
        msg = 'The HT comparison needs a converged, higher-precision result at the same dof'
        raise ValueError(msg)
    token = factors[1]
    return float(token), half_printed_step(token)


def agreement_targets(summary, ht_chi2):
    section = summary.split(ALL_INCLUDED, 1)[1]
    matches = re.search(
        r'Rp:\s+([\d.]+)\s+Rwp:\s+([\d.]+)\s+Rexp:\s+([\d.]+)\s+Chi2:\s+([\d.]+)',
        section,
    )
    counts = re.search(r'N-P\+C:\s*(\d+)', section)
    if matches is None or counts is None:
        msg = 'The FullProf summary is missing the all-included factors or degrees of freedom'
        raise ValueError(msg)
    yield 'agreement.dof', int(counts[1]), 0
    for name, value in zip(ACTIVE_FACTORS, matches.groups(), strict=True):
        actual, margin = (
            ht_chi2 if name == 'Chi2' and ht_chi2 is not None else (float(value), tolerance(value))
        )
        yield f'agreement.{name}', actual, margin


def wanted_table(root, case):
    control = (root / f'Sequential-Modes/{case}.pcr').read_text()
    summary = (root / f'FullProf-8.50/{case}.sum').read_text()
    output = (root / f'FullProf-8.50/{case}.out').read_text()
    rows = [
        f'{key}\t{value:.17g}\t{margin:.17g}\t{int(free)}'
        for key, value, margin, free in mode_targets(control, summary, output)
    ]
    ht_chi2 = None
    if case == CASES[0]:
        symmetric = (root / HT_SYMMETRIC_OUTPUT).read_text()
        symmetric_aperture_rows(symmetric)
        ht_chi2 = ht_unrestrained_chi2(output, symmetric)
    rows += [
        f'{key}\t{value:.17g}\t{margin:.17g}\t-1'
        for key, value, margin in (*phase_targets(summary), *agreement_targets(summary, ht_chi2))
    ]
    return '\n'.join(rows) + '\n'


def unrestrained_table(root):
    """The magnetic modes of the HT fit without restraints, each with its s.u., and its Chi2.

    The original control restrains every mode to 0.01 with a sigma of 0.03, so that fit's
    values and s.u. repeat the restraint. They do not come from the observations.
    """
    case = CASES[0]
    control = (root / f'Sequential-Modes/{case}.pcr').read_text()
    output = (root / f'FullProf-8.50/{case}.out').read_text()
    scales = mode_norms(control, output, 'magnetic')
    modes = (root / HT_MODES).read_text()
    ht_unrestrained_chi2(output, modes)
    symmetric_aperture_rows(modes)
    printed = re.findall(
        r'(?m)^\s*(A(\d+)_\S+)\s+([-\d.]+)\s+[-\d.]+\s+([\d.]+)$',
        modes.split(MODE_HEADING, 1)[1],
    )
    rows = []
    for (name, number, value, sigma), (start_name, _, code) in zip(
        printed, mode_block(control, 'MA_MODES', 3), strict=True
    ):
        if name != start_name:
            msg = f'The unrestrained mode {name!r} does not match the PCR row {start_name!r}'
            raise ValueError(msg)
        norm = scales[int(number)]
        free = int(float(code) != 0)
        rows.append(
            f'magnetic.{number}\t{float(value) * norm:.17g}\t{float(sigma) * norm:.17g}\t{free}'
        )
    chi2, margin = ht_unrestrained_chi2(output, (root / HT_UNRESTRAINED).read_text())
    rows.append(f'agreement.Chi2\t{chi2:.17g}\t{margin:.17g}\t-1')
    return '\n'.join(rows) + '\n'


def save_unrestrained_excerpt(path, *, symmetric=False, modes=False):
    output = path.read_text()
    if 'Strong DIVERGENCE' in output or 'GENERAL LINEAR RESTRAINTS' in output:
        msg = 'The FullProf control output must finish without linear restraints or divergence'
        raise ValueError(msg)
    convergence = re.search(
        r'^\s*=> CYCLE No\.:\s+\d+\n\s*=>\s+Convergence reached at this CYCLE[^\n]*',
        output,
        re.MULTILINE,
    )
    if convergence is None:
        msg = 'The FullProf unrestrained run must reach convergence before its cycle limit'
        raise ValueError(msg)
    start = output.index(ALL_INCLUDED)
    end = output.index('Conventional Rietveld', start)
    factors = output[output.rfind('\n', 0, start) + 1 : output.index('\n', end)]
    excerpt = convergence[0].strip('\n') + '\n\n' + factors
    restrained = (ROOT / f'FullProf-8.50/{CASES[0]}.out').read_text()
    ht_unrestrained_chi2(restrained, excerpt)
    if symmetric:
        apertures = symmetric_aperture_rows(output)
        lines = [
            f' => Further shape parameters (S_L and D_L):   {sl}   {dl}' for sl, dl in apertures
        ]
        excerpt = '\n'.join(lines) + '\n\n' + excerpt
    destination = HT_SYMMETRIC_OUTPUT if symmetric else HT_UNRESTRAINED
    if modes:
        table = output.split(MODE_HEADING, 1)[1].strip('\n').split('\n\n', 1)[0]
        excerpt += f'\n\n {MODE_HEADING}\n\n{table}'
        destination = HT_MODES
    (ROOT / destination).write_text(
        '\n'.join(line.rstrip() for line in excerpt.splitlines()).rstrip() + '\n'
    )


def ht_symmetric_endpoint(endpoint):
    # FullProf writes NCY=5000 as "***" in the final PCR. The forward calculation ignores NCY.
    cycle_record = b'!NCY  Eps  R_at  R_an  R_pr  R_gl\n***'
    if endpoint.count(cycle_record) != 1:
        msg = 'The final PCR must have the FullProf cycle count overflow'
        raise ValueError(msg)
    return endpoint.replace(cycle_record, cycle_record[:-3] + b' 20', 1)


def ht_symmetric_plot(plot, output):
    bank = plot.split(b'REFLECTION LIST:', 1)[0]
    lines = bank.splitlines()
    cycle = re.search(r'CYCLE No\.:\s*(\d+)\s*=>\s+Convergence reached', output)
    if (
        cycle is None
        or len(lines) != 403
        or lines[1].split()
        != [b'OBS-CALC', b'Pattern', b'#', b'1', b'at', b'CYCLE:', cycle[1].encode()]
    ):
        msg = 'The plot must contain the 400-channel bank from the converged FullProf cycle'
        raise ValueError(msg)
    return bank


def freeze(
    source,
    run,
    ht_unrestrained_output=None,
    ht_symmetric_output=None,
    ht_symmetric_endpoint_path=None,
    ht_symmetric_plot_path=None,
    ht_modes_output=None,
):
    symmetric_capture = (ht_symmetric_output, ht_symmetric_endpoint_path, ht_symmetric_plot_path)
    if any(path is not None for path in symmetric_capture) and None in symmetric_capture:
        msg = 'Capture the symmetric final PCR, profile and output together'
        raise ValueError(msg)
    for directory in ('Sequential-Modes', 'Data-D1B', 'FullProf-8.50'):
        (ROOT / directory).mkdir(exist_ok=True)
    originals = {}
    for case in CASES:
        name = f'Sequential-Modes/{case}.pcr'
        original = (source / name).read_bytes()
        originals[name] = hashlib.sha256(original).hexdigest()
        path = next(line for line in original.splitlines() if b'\\Data-D1B\\' in line)
        corrected = original.replace(path, path.replace(b'\\', b'/'), 1)
        if corrected != (run / 'inputs' / f'{case}.pcr').read_bytes():
            msg = f'The as-run {case} control differs beyond the recorded path correction'
            raise ValueError(msg)
        (ROOT / name).write_bytes(corrected)
        data = 'Data-D1B/' + path.rsplit(b'\\', 1)[1].decode()
        observations = (source / data).read_bytes()
        if observations != (run.parent / data).read_bytes():
            msg = f'The as-run observations differ from the archive data in {data}'
            raise ValueError(msg)
        (ROOT / data).write_bytes(observations)
    reflection = (source / 'Sequential-Modes/hkl2.hkl').read_bytes()
    if reflection != (run / 'hkl2_1.hkl').read_bytes():
        msg = 'The as-run external reflection file differs from the original hkl2.hkl'
        raise ValueError(msg)
    (ROOT / 'Sequential-Modes/hkl2_1.hkl').write_bytes(reflection)
    for case in CASES:
        for suffix in ('sum', 'out', 'fit.log'):
            name = f'{case}.{suffix}'
            (ROOT / 'FullProf-8.50' / name).write_bytes((run / name).read_bytes())
    if ht_unrestrained_output is not None:
        save_unrestrained_excerpt(ht_unrestrained_output)
    if ht_symmetric_output is not None:
        ht = (ROOT / f'Sequential-Modes/{CASES[0]}.pcr').read_bytes()
        (ROOT / HT_SYMMETRIC_CONTROL).write_bytes(ht_symmetric_control(ht))
        save_unrestrained_excerpt(ht_symmetric_output, symmetric=True)
        endpoint = ht_symmetric_endpoint(ht_symmetric_endpoint_path.read_bytes())
        plot = ht_symmetric_plot(
            ht_symmetric_plot_path.read_bytes(), ht_symmetric_output.read_text()
        )
        (ROOT / HT_SYMMETRIC_ENDPOINT).write_bytes(endpoint)
        (ROOT / HT_SYMMETRIC_PLOT).write_bytes(plot)
    if ht_modes_output is not None:
        save_unrestrained_excerpt(ht_modes_output, symmetric=True, modes=True)
    (ROOT / HT_MODE_TARGETS).write_text(unrestrained_table(ROOT))
    for case in CASES:
        (ROOT / f'{case}.tsv').write_text(wanted_table(ROOT, case))
    manifest = {
        'archive': 'FP_tests.zip / FP_tests/Ho2BaCuO5/CW',
        'original_control_sha256': originals,
        'files': {
            path.relative_to(ROOT).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for directory in ('Sequential-Modes', 'Data-D1B', 'FullProf-8.50')
            for path in sorted((ROOT / directory).iterdir())
        },
    }
    (ROOT / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('run', type=Path)
    parser.add_argument('--ht-unrestrained-output', type=Path)
    parser.add_argument('--ht-symmetric-output', type=Path)
    parser.add_argument('--ht-symmetric-endpoint', type=Path)
    parser.add_argument('--ht-symmetric-plot', type=Path)
    parser.add_argument('--ht-modes-output', type=Path)
    args = parser.parse_args()
    freeze(
        args.source,
        args.run,
        args.ht_unrestrained_output,
        args.ht_symmetric_output,
        args.ht_symmetric_endpoint,
        args.ht_symmetric_plot,
        args.ht_modes_output,
    )
