#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Fit one example in diffraction-lib and write its curves for the fit-quality page.

Run it with a Python that has diffraction-lib installed, never from a test:

    python tools/comparison/run_diffraction_lib.py <case> --commit SHA [--incompatible REASON]
    python tools/comparison/run_diffraction_lib.py <simulation> --commit SHA --calculate

The case's committed project is copied into the schema diffraction-lib reads (schema 1, its
profile names, positional numbers, its Levenberg-Marquardt minimizer), fitted from the committed
start and written to ``knowledge/comparison/<case>/diffraction-lib/``: one ``<bank>.csv`` per
experiment and ``reference.json``. A scan is fitted on its template file only, as FullProf's
reference is. ``--incompatible`` records why the model cannot be expressed and fits nothing.
``--calculate`` calculates a simulation at its committed values instead and writes ``start.npz``
(``x`` and ``calculated``): the witness that both programs compute the same profile.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.metadata
import json
import re
import shlex
import shutil
import sys
import tempfile
import time
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
CLI_DIR = ROOT / 'docs' / 'user' / 'cli'
OUT_DIR = ROOT / 'knowledge' / 'comparison'
# edi's profile names and the names diffraction-lib gives the same profiles.
PEAK = {
    'cwl_tch_pseudo_voigt': 'cwl-pseudo-voigt',
    'cwl_tch_pseudo_voigt_fcj': 'cwl-thompson-cox-hastings',
}
PEAK_FIELDS = {
    'function': 'type',
    'cutoff_widths': 'cutoff_fwhm',
    'asym_fcj_sl': 'asym_fcj_1',
    'asym_fcj_dl': 'asym_fcj_2',
}
PROFILE_FIELD = re.compile(r'(?m)^_(?:peak|peak_profile|instrument_profile)\.(\w+) ([^\n]+)$')
SAMPLE = re.compile(
    r'(?m)^loop_\n((?:_microstructure\.\w+\n)+)((?:[^\s_][^\n]*\n)+?)'
    r'(?=\s*(?:loop_|_|data_)|\Z)'
)
SAMPLE_WIDTHS = {'size_gauss', 'strain_gauss', 'size_lorentz', 'strain_lorentz'}
# diffraction-lib computes TCH with FCJ asymmetry in its crysfml calculator only.
CALCULATOR = {'cwl-thompson-cox-hastings': 'crysfml'}
# diffraction-lib reads no exponent, so such numbers are written out positionally.
EXPONENT = re.compile(r'(?<![\w.])[-+]?\d+(?:\.\d*)?[eE][-+]?\d+(?![\w.])')
MINIMIZER = 'lmfit (leastsq)'


def legacy_profile_field(match: re.Match[str]) -> str:
    field, value = match.groups()
    if field in {'function', 'type'}:
        value = PEAK.get(value.replace('-', '_'), value.replace('_', '-'))
    field = PEAK_FIELDS.get(field, field.replace('asym_bb_', 'asym_beba_'))
    return f'_peak.{field} {value}'


def legacy_sample_widths(text: str) -> str:
    """Translate a shared isotropic sample into the external engine's experiment terms."""
    if re.search(
        r'(?m)^_(?:microstructure_(?:shape|size_coefficient|strain_coefficient)|'
        r'instrument_profile_table)\.',
        text,
    ):
        raise ValueError('diffraction-lib comparison does not represent this profile model')
    sample = SAMPLE.search(text)
    if sample is None:
        return text
    fields = [line.partition('.')[2] for line in sample[1].splitlines()]
    rows = [dict(zip(fields, shlex.split(line), strict=True)) for line in sample[2].splitlines()]
    if any(
        row.get(key, 'none') not in {'none', 'isotropic'}
        for row in rows
        for key in ('size_model', 'strain_model')
    ):
        raise ValueError('diffraction-lib comparison requires an isotropic sample')
    text = text[: sample.start()] + text[sample.end() :]
    cw = bool(re.search(r'(?m)^_peak_profile\.function cwl_', text))
    for field in sorted(SAMPLE_WIDTHS):
        values = {row.get(field, '0') for row in rows}
        active = {
            value
            for value in values
            if value not in {'.', '?'}
            and (value.endswith('()') or float(value.partition('(')[0]) != 0)
        }
        if not active:
            continue
        if len(values) != 1 or (len(rows) > 1 and next(iter(active)).endswith('()')):
            raise ValueError(f'diffraction-lib comparison cannot share distinct {field} widths')
        value = next(iter(active))
        kind, form = field.split('_')
        if cw and form == 'gauss':
            raise ValueError(f'diffraction-lib comparison cannot express CW {field}')
        if cw:
            suffix = 'x' if kind == 'strain' else 'y'
            expression = rf'(?m)^_instrument_profile\.broad_lorentz_{suffix} (\S+)$'
            instrument = re.search(expression, text)
            if instrument and (
                instrument[1].endswith('()') or float(instrument[1].partition('(')[0]) != 0
            ):
                raise ValueError(f'diffraction-lib cannot combine separate {field} terms')
            text = re.sub(expression, '', text)
            key = f'broad_lorentz_{suffix}'
        else:
            key = f'broad_{form}_{kind}'
        text = f'{text.rstrip()}\n_peak.{key} {value}\n'
    return text


def convert(text: str, *, analysis: bool) -> str:
    text = re.sub(r'(?m)^_edi\.schema_version [1-6]$', '_edi.schema_version 1', text)
    text = re.sub(r'(?m)^(_data_range\.(?:two_theta|time_of_flight))_step ', r'\1_inc ', text)
    text = PROFILE_FIELD.sub(legacy_profile_field, legacy_sample_widths(text))
    text = EXPONENT.sub(
        lambda m: np.format_float_positional(float(m[0]), unique=True, trim='-'), text
    )
    # edi names its own engine; diffraction-lib takes the one its profile needs, or its default.
    text = re.sub(r'(?m)^_calculator\.type crysta\n', '', text)
    for peak, calculator in CALCULATOR.items():
        if f'_peak.type {peak}\n' in text and '_calculator.type' not in text:
            text = text.replace(
                f'_peak.type {peak}\n', f'_peak.type {peak}\n\n_calculator.type {calculator}\n', 1
            )
    # diffraction-lib ids are letters, digits and underscores; edi also allows a dot.
    text = re.sub(
        r'(?m)(^loop_\n_background\.id\n(?:_background\.\S+\n)*)((?:\S+ .*\n)+)',
        lambda m: m[1] + re.sub(r'(?m)^(\S+)', lambda r: r[1].replace('.', '_'), m[2]),
        text,
    )
    if analysis:
        # The scan's template file is fitted alone, so the scan settings go.
        text = re.sub(r'(?m)^_(minimizer|sequential_fit)\.\S+ .*\n', '', text)
        text = re.sub(r'(?m)^_fitting_mode\.type sequential$', '_fitting_mode.type single', text)
        text = text.replace(
            '_fitting_mode.type', f'_minimizer.type "{MINIMIZER}"\n\n_fitting_mode.type', 1
        )
    return text


def copy_project(case: str, into: Path) -> Path:
    project = into / case
    shutil.copytree(CLI_DIR / case / 'project', project)
    for path in sorted(project.rglob('*.edi')):
        text = path.read_text(encoding='utf-8')
        path.write_text(convert(text, analysis=path.parent.name == 'analysis'), encoding='utf-8')
    return project


def write_curves(experiment, path: Path) -> None:
    data = experiment.data
    status = np.asarray(data.calc_status, dtype=str)
    included = status != 'excl'
    columns = {
        'x': np.asarray(data.unfiltered_x, dtype=float),
        'observed': np.full(status.size, np.nan),
        'sigma': np.full(status.size, np.nan),
        'calculated': np.full(status.size, np.nan),
        'background': np.full(status.size, np.nan),
    }
    # diffraction-lib returns its arrays on the included points only.
    for name, source in (
        ('observed', 'intensity_meas'),
        ('sigma', 'intensity_meas_su'),
        ('calculated', 'intensity_calc'),
        ('background', 'intensity_bkg'),
    ):
        columns[name][included] = np.asarray(getattr(data, source), dtype=float)
    with path.open('w', encoding='utf-8') as handle:
        handle.write(','.join([*columns, 'included']) + '\n')
        for row in range(status.size):
            values = [f'{columns[name][row]:.10g}' for name in columns]
            handle.write(','.join([*values, str(int(included[row]))]) + '\n')


def cells(project) -> dict[str, dict[str, list[float | None]]]:
    """Each structure's fitted cell lengths with their uncertainties."""
    return {
        structure.name: {
            axis: [
                float(getattr(structure.cell, f'length_{axis}').value),
                getattr(structure.cell, f'length_{axis}').uncertainty,
            ]
            for axis in 'abc'
        }
        for structure in project.structures
    }


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def calculate(case: str, out: Path) -> dict:
    """Calculate a one-experiment simulation at its committed values into ``start.npz``."""
    import easydiffraction as ed  # noqa: PLC0415

    with tempfile.TemporaryDirectory() as scratch:
        project = ed.Project.load(str(copy_project(case, Path(scratch))))
        # Without measured points the first calculation runs before the background is laid on
        # the grid; the second includes it.
        project.analysis.calculate()
        project.analysis.calculate()
        (experiment,) = project.experiments
        np.savez(
            out / 'start.npz',
            x=np.asarray(experiment.data.x, dtype=float),
            calculated=np.asarray(experiment.data.intensity_calc, dtype=float),
        )
    return {'scope': 'calculation', 'artifacts_sha256': {'start.npz': digest(out / 'start.npz')}}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    parser.add_argument('case')
    parser.add_argument('--commit', required=True, help='the diffraction-lib commit installed')
    parser.add_argument('--incompatible', metavar='REASON')
    parser.add_argument('--calculate', action='store_true', help='calculate a simulation')
    args = parser.parse_args(argv)
    out = OUT_DIR / args.case / 'diffraction-lib'
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    record = {
        'program': 'diffraction-lib',
        'version': importlib.metadata.version('easydiffraction'),
        'commit': args.commit,
        'model_compatible': args.incompatible is None,
    }
    if args.incompatible:
        record['reason'] = args.incompatible
    elif args.calculate:
        record.update(calculate(args.case, out))
    else:
        import easydiffraction as ed  # noqa: PLC0415

        with tempfile.TemporaryDirectory() as scratch:
            project = ed.Project.load(str(copy_project(args.case, Path(scratch))))
            n_free = sum(
                1 for parameter in project.parameters if getattr(parameter, 'free', False)
            )
            started = time.perf_counter()
            project.analysis.fit()
            elapsed = time.perf_counter() - started
            result = project.analysis.fit_result
            for experiment in project.experiments:
                write_curves(experiment, out / f'{experiment.name}.csv')
            banks = [experiment.name for experiment in project.experiments]
            cell = cells(project)
        record.update(
            minimizer=MINIMIZER,
            n_free=n_free,
            success=bool(result.success.value),
            iterations=int(result.iterations.value),
            fit_seconds=round(elapsed, 1),
            banks=banks,
            cells=cell,
            artifacts_sha256={path.name: digest(path) for path in sorted(out.glob('*.csv'))},
        )
    (out / 'reference.json').write_text(
        json.dumps(record, indent=2, ensure_ascii=False) + '\n', encoding='utf-8'
    )
    print(json.dumps(record))
    return 0


if __name__ == '__main__':
    sys.exit(main())
