#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Execute the CLI projects and compare each against its expected.json.

The projects live under ``docs/user/cli/<id>/`` — a ``project/`` directory ``python -m edi``
fits and an ``expected.json`` of the quantities it must reproduce — and the registry
``docs/user/cli/projects.yml`` declares which of them are in the EXECUTING set. Without a
selection this runs the executing set's CI part: CI and ``pixi run verify`` call it that way, so a
project in it cannot drift unnoticed. A project also marked ``offline: true`` (owner: a slow check
does not go into CI) stays executing but runs only when asked for explicitly —
``--offline`` runs every offline project, ``--project <id>`` any executing one. ``--project``
otherwise narrows the run for diagnosis.

Per project, every unit in its ``expected.json`` runs ``python -m edi`` on a disposable copy
(the project tree is never written) with ``--report machine --verbosity full``:

- a top-level ``quantities`` block — the default invocation;
- each ``variants.<name>`` block — the descent ``<name>`` with ``-`` spelled ``_`` (the corpus
  names its variants after the descent they pin), DECLARED as ``_minimizer.descent`` in the
  copy's ``analysis/analysis.edi`` (the CLI carries no minimization condition); or
  ``asymmetry-off``, the copy with every Bérar-Baldinozzi coefficient fixed at 0, which compares
  a model whose asymmetry form differs between programs on everything else; or ``form-factor-j0``,
  the copy with every magnetic form factor at <j0> alone, as FullProf's are; any other name fails;
- an ``edi`` block — the default invocation (the corpus's per-entry-point overlay);
- a ``calc`` block — ``python -m edi calc`` instead, for a simulation, which has no data to fit.

A ``references`` block keeps the values another program fitted with a model the example no longer
has. They are compared with a fit of the fixed copy of that former example, which the block names,
beside the example's own pins.

A record with ``"template": true`` belongs to a scan and fits its template file alone, as a single
fit, in every unit: the scan's experiment already holds that file's points. A variant block may
name the status its fit ends with (``"status": "max_iter"``): a fit the engine stops after its
allowed resumes, though every value has settled. Every other fit must end ``done``.

A quantity is a key of the machine record (``param.<label>.value`` included), or
``results[<x>].<column>`` — the ``analysis/results.csv`` row a scan wrote whose ``diffrn.*`` value
is ``<x>``, or, when ``<x>`` is not a number, the row of the data file or series point named
``<x>``. Scan pins are compared to raw terminal results of fresh completed prefixes; each
written CSV cell must also equal its declared reporting projection. Every non-null
``tol_abs``/``tol_rel`` bound must hold; a fit's record must say ``status=done``. Every
deviation is reported, never only the first, and any deviation is red.

``--settings <project-dir>`` prints :func:`loaded_settings` as JSON instead: an external shipment
check reads a project's settings through edi's own loader this way, never by scanning text.
"""

from __future__ import annotations

import argparse
import contextlib
import csv
import io
import json
import math
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from decimal import ROUND_CEILING, ROUND_HALF_UP, Decimal, InvalidOperation
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools/checks'))
import case_records  # noqa: E402

from tools.testing.project_fixtures import fixture_case, fixture_manifest  # noqa: E402

CLI_DIR = Path('docs') / 'user' / 'cli'
REGISTRY = CLI_DIR / 'projects.yml'
# <technique>_<sample>[-<instrument>][_<variant>], two or three kebab-case parts: a variant only
# when it tells the user something, such as simulation or scan.
PROJECT_ID = re.compile(r'[a-z0-9]+(?:-[a-z0-9]+)*(?:_[a-z0-9]+(?:-[a-z0-9]+)*){1,2}')
RESULTS_KEY = re.compile(r'results\[(?P<key>[^\]]+)\]\.(?P<column>.+)')
FIT_TIMEOUT_S = 900

# Settings the loaded model does not own as physics: file bookkeeping, free text and data.
_SKIPPED_CATEGORIES = frozenset({'edi', 'metadata', 'data', 'refln'})
_NUMBER = re.compile(r'(?P<value>[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)(?P<esd>\(\d*\))?')


# ----------------------------------------------------------------------
#  Registry
# ----------------------------------------------------------------------


# A case's record keys in the registry (ADR-0080): its diffraction-lib tutorial, and how its
# tutorials get their inputs.
RECORD_NAMES = ('diffraction-lib', 'follows-diffraction-lib')
RECORD_TEXT = ('title', 'short-name')
RECORD_FLAGS = ('structure-by-hand', 'data-from-file')


def check_record_names(path: Path, pid: str, row: dict) -> None:
    """Refuse a row naming two diffraction-lib tutorials, or a name that is not text."""
    named = [name for name in RECORD_NAMES if name in row]
    if len(named) > 1:
        raise ValueError(
            f'{path}: {pid}: give diffraction-lib or follows-diffraction-lib, not both'
        )
    if named and not (isinstance(row[named[0]], str) and row[named[0]]):
        raise TypeError(f'{path}: {pid}: {named[0]} must be a tutorial name')
    for key in RECORD_TEXT:
        if key in row and not (isinstance(row[key], str) and row[key].strip()):
            raise TypeError(f'{path}: {pid}: {key} must be text')
    offered = row.get('interfaces', ['cli'])
    if not isinstance(offered, list) or not offered or set(offered) - set(case_records.INTERFACES):
        raise ValueError(
            f'{path}: {pid}: interfaces must list some of {", ".join(case_records.INTERFACES)}'
        )


def registry(root: Path) -> list[dict]:
    """The registered projects, fail-closed: ``[{'id': str, 'executing': bool}]``.

    An optional boolean ``offline`` is only meaningful on an executing project; an optional boolean
    ``user-facing`` puts the project in the app's example list, and an optional ``app-only`` reason
    lists it there before it has its catalogue form (ADR-0048; example_catalogue.py holds the set).
    An optional boolean ``verification`` marks a verification project (ADR-0031), which is never an
    app example. A case's record keys (ADR-0080): ``diffraction-lib`` or
    ``follows-diffraction-lib``, the tutorial's name, the booleans ``structure-by-hand`` and
    ``data-from-file``, and the list ``interfaces`` for a case without a Python tutorial.
    """
    path = root / REGISTRY
    data = yaml.safe_load(path.read_text(encoding='utf-8'))
    if not isinstance(data, dict) or data.get('schema') != 1:
        raise ValueError(f'{path}: expected a mapping with schema: 1')
    projects = data.get('projects')
    if not isinstance(projects, list) or not projects:
        raise ValueError(f'{path}: projects must be a non-empty list')
    seen: set[str] = set()
    for row in projects:
        keys = {
            'id',
            'executing',
            'offline',
            'user-facing',
            'app-only',
            'verification',
            'interfaces',
        }
        keys |= set(RECORD_FLAGS) | set(RECORD_NAMES) | set(RECORD_TEXT)
        if not isinstance(row, dict) or set(row) - keys:
            raise ValueError(
                f'{path}: each project is {{id, executing[, offline][, user-facing]'
                f'[, app-only][, verification][, the case record keys]}}, got {row!r}'
            )
        pid = row.get('id')
        if not isinstance(pid, str) or not PROJECT_ID.fullmatch(pid):
            raise ValueError(f'{path}: project id {pid!r} is not <technique>_<sample>[_<variant>]')
        if not isinstance(row.get('executing'), bool):
            raise TypeError(f'{path}: {pid}: executing must be true or false')
        for flag in ('offline', 'user-facing', 'verification', *RECORD_FLAGS):
            if flag in row and not isinstance(row[flag], bool):
                raise TypeError(f'{path}: {pid}: {flag} must be true or false')
        check_record_names(path, pid, row)
        if 'app-only' in row and not (isinstance(row['app-only'], str) and row['app-only']):
            raise TypeError(f'{path}: {pid}: app-only must be its reason')
        if row.get('offline') and not row['executing']:
            raise ValueError(f'{path}: {pid}: offline applies only to an executing project')
        if row.get('verification') and (row.get('user-facing') or 'app-only' in row):
            raise ValueError(f'{path}: {pid}: a verification project is not an app example')
        if pid in seen:
            raise ValueError(f'{path}: duplicate project id {pid!r}')
        seen.add(pid)
    return projects


def ci_projects(projects: list[dict]) -> list[str]:
    """The ids CI and ``pixi run verify`` execute: executing and not offline."""
    return [row['id'] for row in projects if row['executing'] and not row.get('offline')]


def offline_projects(projects: list[dict]) -> list[str]:
    """The executing ids run only on explicit request (``--offline``) — slow checks."""
    return [row['id'] for row in projects if row['executing'] and row.get('offline')]


# ----------------------------------------------------------------------
#  Loaded settings (the shipment check's token source)
# ----------------------------------------------------------------------


def _tokens(line: str) -> list[str]:
    lexer = shlex.shlex(line, posix=True)
    lexer.whitespace_split = True
    lexer.commenters = '#'
    return list(lexer)


def _parse_edi(text: str) -> list[tuple[str, str, str, str | None]]:
    """``(category, attribute, raw value, loop row id)`` for every item of one .edi file."""
    items: list[tuple[str, str, str, str | None]] = []
    lines = text.splitlines()
    index = 0
    while index < len(lines):
        line = lines[index]
        index += 1
        if line.startswith(';'):  # a multi-line text field: skip to its closing ';'
            while index < len(lines) and not lines[index].startswith(';'):
                index += 1
            index += 1
            continue
        tokens = _tokens(line)
        if not tokens or tokens[0].startswith('data_'):
            continue
        if tokens[0] == 'loop_':
            names: list[str] = []
            while index < len(lines) and lines[index].strip().startswith('_'):
                names.append(lines[index].strip())
                index += 1
            values: list[str] = []
            while index < len(lines):
                row = lines[index].strip()
                if not row or row.startswith(('_', 'loop_', 'data_')):
                    break
                values.extend(_tokens(row))
                index += 1
            for start in range(0, len(values) - len(names) + 1, len(names) or 1):
                row_values = values[start : start + len(names)]
                row_id = row_values[0] if row_values else None
                for name, value in zip(names, row_values, strict=True):
                    category, _, attribute = name[1:].partition('.')
                    items.append((category, attribute, value, row_id))
            continue
        if tokens[0].startswith('_') and len(tokens) >= 2:
            category, _, attribute = tokens[0][1:].partition('.')
            items.append((category, attribute, ' '.join(tokens[1:]), None))
    return items


def _settings_of_saved_tree(tree: Path) -> dict[str, dict[str, dict]]:
    settings: dict[str, dict[str, dict]] = {}
    for path in sorted(tree.rglob('*.edi')):
        relative = path.relative_to(tree).as_posix()
        for category, attribute, raw, row_id in _parse_edi(path.read_text(encoding='utf-8')):
            if category in _SKIPPED_CATEGORIES or raw in {'?', '.'} or attribute == 'id':
                continue
            where = f'{relative}:_{category}.{attribute}' + (f'[{row_id}]' if row_id else '')
            number = _NUMBER.fullmatch(raw)
            if number:
                setting = {'value': float(number['value']), 'refined': number['esd'] is not None}
                settings.setdefault(attribute, {})[where] = setting
            elif (
                attribute.endswith('type')
                or category == 'experiment_type'
                or (category, attribute) == ('peak_profile', 'function')
            ):
                settings.setdefault(raw, {})[where] = {'value': raw}
            elif category in {'minimizer', 'sequential_fit'}:
                # A declared fit condition that is a name, not a number
                # (`_minimizer.descent`, `_sequential_fit.template_file`), is exercised
                # under its item name.
                settings.setdefault(attribute, {})[where] = {'value': raw}
    return settings


def loaded_settings(project_dir: str | Path) -> dict[str, dict[str, dict]]:
    """Every exercise token the LOADED model consumes, with each occurrence's setting.

    The project is loaded through edi's own loader and re-saved, and only that canonical output is
    read — so a word in a comment, in ``PROVENANCE.md``, on the docs page or in any field the
    loader ignores is not a token. A token is a numeric setting's name (``broad_gauss_sigma_0``,
    ``scale``), a profile value (``tof_jorgensen``) or the item name of a fit condition that is a
    name (``descent``, ``template_file``). Returns
    ``{token: {occurrence: setting}}``: the occurrence names the file, item and loop row, so the
    same parameter in two experiments stays two entries; a numeric setting is
    ``{'value': float, 'refined': bool}``, a type value ``{'value': str}``.
    """
    import edi  # noqa: PLC0415 — the compiled loader, imported only where a project is loaded

    with tempfile.TemporaryDirectory(
        prefix='edi-cli-settings-', dir=os.environ.get('RUNNER_TEMP') or None
    ) as scratch:
        saved = Path(scratch) / 'project'
        # save_as narrates on stdout; --settings prints JSON there, so the narration is dropped.
        with contextlib.redirect_stdout(io.StringIO()):
            edi.Project.load(str(project_dir)).save_as(str(saved))
        return _settings_of_saved_tree(saved)


# ----------------------------------------------------------------------
#  Execution
# ----------------------------------------------------------------------


_ASYMMETRY = re.compile(r'(?m)^(_instrument_profile\.asym_(?:bb_[ab][01]|fcj_(?:sl|dl))) .*$')


_FREE_WAVELENGTH = re.compile(r'(?m)^(_instrument\.setup_wavelength \S+?)\([^)\n]*\)$')


def hold_wavelength(project: Path) -> int:
    """Hold every free wavelength of the project copy at its start, as FullProf's fits do."""
    changed = 0
    for path in sorted((project / 'experiments').glob('*.edi')):
        text, count = _FREE_WAVELENGTH.subn(r'\1', path.read_text(encoding='utf-8'))
        changed += count
        path.write_text(text, encoding='utf-8')
    return changed


def wavelength_held(project: Path) -> None:
    """The project copy with its free wavelength held; it must have one."""
    if not hold_wavelength(project):
        raise ValueError('wavelength-held: the project frees no wavelength')


def fix_asymmetry_off(project: Path) -> None:
    """Fix every Bérar-Baldinozzi or FCJ asymmetry coefficient of the project copy at 0.

    A free wavelength is held too, as in the FullProf fit this copy is compared with.
    """
    hold_wavelength(project)
    changed = 0
    for path in sorted((project / 'experiments').glob('*.edi')):
        text, count = _ASYMMETRY.subn(r'\1 0', path.read_text(encoding='utf-8'))
        changed += count
        path.write_text(text, encoding='utf-8')
    if not changed:
        raise ValueError('asymmetry-off: the project has no asymmetry coefficients')


def fit_template_only(project: Path, source: Path | None = None) -> None:
    """Make a scan copy fit its template file alone: a single fit, or a joint one of its banks."""
    analysis = project / 'analysis' / 'analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    if not re.search(r'(?m)^_fitting_mode\.type sequential$', text):
        raise ValueError('template: the project is not a scan')
    text = re.sub(r'(?m)^_sequential_fit\.\S+ .*\n', '', text)
    mode = 'joint' if '_sequential_fit_experiment.' in text else 'single'
    text = re.sub(r'(?m)^_fitting_mode\.type sequential$', f'_fitting_mode.type {mode}', text)
    analysis.write_text(text, encoding='utf-8')
    for path in (project / 'experiments').glob('*.edi'):
        path.write_text(
            _template_file_linked(path.read_text(encoding='utf-8'), source), encoding='utf-8'
        )


_SCAN_LINK = re.compile(
    r'(?m)^_data_source\.file_name (\S+)\n_data_source\.collection_id (\S+)-scan-files\n'
    r'(?:_data_source\.(?:digest|bytes|file_count) \S+\n)+'
)


def _template_file_linked(experiment: str, source: Path | None = None) -> str:
    """The experiment reading its template file from the case's `scan` folder."""

    def link_source(link: re.Match[str]) -> str:
        case = source or ROOT / CLI_DIR / link[2]
        path = (case / 'scan' / link[1]).as_posix()
        return f'_data_source.file_name {link[1]}\n_data_source.path "{path}"\n'

    return _SCAN_LINK.sub(link_source, experiment)


def form_factor_j0(project: Path) -> None:
    """Set every magnetic form factor of the project copy to <j0> alone, as FullProf's are.

    Its coefficients are fixed, as a coefficient the approximation does not use cannot be free.
    """
    changed = 0
    for path in sorted((project / 'structures').glob('*.edi')):
        lines = path.read_text(encoding='utf-8').split('\n')
        out: list[str] = []
        index = 0
        while index < len(lines):
            out.append(lines[index])
            if lines[index].strip() != 'loop_' or index + 1 >= len(lines):
                index += 1
                continue
            header: list[str] = []
            index += 1
            while index < len(lines) and lines[index].startswith('_'):
                header.append(lines[index].strip())
                out.append(lines[index])
                index += 1
            if '_magnetic_form_factor.approximation' not in header:
                continue
            column = header.index('_magnetic_form_factor.approximation')
            coefficients = [k for k, name in enumerate(header) if name.endswith('_coefficient')]
            while (
                index < len(lines)
                and lines[index].strip()
                and not lines[index].startswith(('_', 'loop_'))
            ):
                cells = lines[index].split()
                cells[column] = 'j0'
                # A coefficient <j0> does not use cannot be free.
                for k in coefficients:
                    cells[k] = re.sub(r'\(.*\)$', '', cells[k])
                out.append(' '.join(cells))
                changed += 1
                index += 1
        path.write_text('\n'.join(out), encoding='utf-8')
    if not changed:
        raise ValueError('form-factor-j0: the project declares no form-factor approximation')


# A variant names a registered descent, or one of these changes to the project copy.
PROJECT_VARIANTS = {
    'asymmetry-off': fix_asymmetry_off,
    'form-factor-j0': form_factor_j0,
    'wavelength-held': wavelength_held,
}

Unit = tuple[str, dict[str, str], dict, Callable[[Path], None] | None, str]


def _units(expected: dict) -> list[Unit]:
    """``(label, conditions, quantities, change, status)`` for every unit of an expected.json.

    The conditions are ``_minimizer.<item>`` values the unit's project copy declares on top of
    the project's own analysis.edi — a variant's descent; empty for the project as committed.
    The change edits the copy for a project variant; None otherwise. The status is the one its
    fit must end with.
    """
    import edi  # noqa: PLC0415

    units: list[Unit] = []
    if 'quantities' in expected:
        units.append(('default', {}, expected['quantities'], None, 'done'))
    descents = set(edi._descent_ids())
    for name, block in expected.get('variants', {}).items():
        status = block.get('status', 'done')
        if name in PROJECT_VARIANTS:
            units.append((name, {}, block['quantities'], PROJECT_VARIANTS[name], status))
            continue
        descent = name.replace('-', '_')
        if descent not in descents:
            raise ValueError(
                f'variant {name!r} names no registered descent {sorted(descents)} and no '
                f'project variant {sorted(PROJECT_VARIANTS)}'
            )
        units.append((name, {'descent': descent}, block['quantities'], None, status))
    if 'edi' in expected:
        units.append(('edi', {}, expected['edi']['quantities'], None, 'done'))
    # A simulation has no data to fit: its unit runs `python -m edi calc` instead.
    if 'calc' in expected:
        units.append(('calc', {}, expected['calc']['quantities'], None, 'done'))
    if not units or not all(unit[2] for unit in units):
        raise ValueError('expected.json declares no quantities to compare')
    return units


def declare_conditions(project: Path, conditions: dict[str, str]) -> None:
    """Declare ``conditions`` as ``_minimizer.<item>`` lines in the project's analysis.edi.

    Each declared item replaces any line already declaring it, so the project states every
    condition exactly once; the rest of the file is kept byte for byte.
    """
    if not conditions:
        return
    analysis = project / 'analysis' / 'analysis.edi'
    lines = analysis.read_text(encoding='utf-8').splitlines() if analysis.exists() else []
    tags = {f'_minimizer.{item}' for item in conditions}
    kept = [line for line in lines if not line.split() or line.split()[0] not in tags]
    declared = [f'_minimizer.{item} {value}' for item, value in conditions.items()]
    analysis.parent.mkdir(parents=True, exist_ok=True)
    analysis.write_text('\n'.join([*kept, '', *declared]) + '\n', encoding='utf-8')


def _results_row(project: Path, key: str) -> dict[str, str]:
    path = project / 'analysis' / 'results.csv'
    with path.open(encoding='utf-8', newline='') as handle:
        rows = list(csv.DictReader(handle))
    target = _float_or_none(key)
    if target is None:
        # A scan whose files carry no diffrn.* value names its row by the data file; a series of
        # joint fits by its point.
        matches = [
            row
            for row in rows
            if Path(row.get('file_path', '')).name == key or row.get('point') == key
        ]
        if len(matches) != 1:
            raise KeyError(f'{len(matches)} results.csv rows fit the file or point {key}')
        return matches[0]
    matches = [
        row
        for row in rows
        if any(
            name.startswith('diffrn.') and _float_or_none(value) == target
            for name, value in row.items()
        )
    ]
    if len(matches) != 1:
        raise KeyError(f'{len(matches)} results.csv rows have a diffrn.* value of {key}')
    return matches[0]


def _float_or_none(value: str | None) -> float | None:
    try:
        return float(value) if value is not None else None
    except ValueError:
        return None


def _check_prefix_rows(rows: list[dict], reproduced: list[dict]) -> None:
    if len(reproduced) != len(rows):
        raise ValueError('raw scan prefix did not complete its exact file walk')
    for original, actual in zip(rows, reproduced, strict=True):
        # A one-experiment scan names its file per row; a series of joint fits names its point.
        walked = 'file_path' if 'file_path' in original else 'point'
        if Path(original[walked]).name != Path(actual.get(walked, '')).name:
            raise ValueError('raw scan prefix changed the file order')
        # Exact reported agreement with the CLI proves the prefix retained its predecessor chain.
        for column, value in original.items():
            if column != 'file_path' and value != actual.get(column):
                raise ValueError(f'raw scan prefix changed reported {column}')


def _experiment_blocks(project) -> list:
    """Every experiment block the engine reports on: each dataset's, or each detector bank's."""
    blocks = []
    for item in project.experiments:
        for dataset in getattr(item, 'datasets', None) or (item,):
            blocks.extend(getattr(dataset, 'banks', None) or (dataset,))
    return blocks


def _raw_outcome_columns(project, outcome) -> dict[str, float]:
    values = {
        'fit_result.reduced_chi_square': outcome.reduced_chi_square,
        'fit_result.iterations': outcome.iterations,
        'fit_result.success': float(outcome.success),
    }
    blocks = _experiment_blocks(project)
    roots = [(f'structures[{item.name}].', item.name + '.') for item in project.structures]
    roots += [(f'experiments[{item.name}].', item.name + '.') for item in blocks]
    if len(project.structures):
        roots.append(('structure.', project.structures[0].name + '.'))
    if blocks:
        roots.append(('experiment.', blocks[0].name + '.'))
    for raw_path, value in outcome.values.items():
        matches = [
            label + raw_path[len(head) :] for head, label in roots if raw_path.startswith(head)
        ]
        if len(matches) != 1:
            raise ValueError(f'raw result path is not uniquely labelled: {raw_path}')
        column = matches[0]
        if column in values:
            raise ValueError(f'duplicate raw result column: {column}')
        values[column] = value
        if raw_path in outcome.uncertainty:
            values[column + '.uncertainty'] = outcome.uncertainty[raw_path]
    return values


def _prefix_files(project: Path, rows: list[dict]) -> list[str]:
    """The data files the scan read for these rows; a series lists them per experiment."""
    if all('file_path' in row for row in rows):
        return [row['file_path'] for row in rows]
    points = {row['point'] for row in rows}
    path = project / 'analysis/results_experiments.csv'
    with path.open(encoding='utf-8', newline='') as handle:
        files = [row['file_path'] for row in csv.DictReader(handle) if row['point'] in points]
    if not files:
        raise ValueError(f'{path} lists no file for the points {sorted(points)}')
    return files


def _prefix_outcome(template: Path, project: Path, rows: list[dict]) -> dict[str, float]:
    import edi  # noqa: PLC0415

    with tempfile.TemporaryDirectory(prefix='raw-scan-', dir=project.parent) as scratch:
        prefix = Path(scratch) / 'project'
        shutil.copytree(template, prefix, symlinks=True)
        data = prefix / 'raw-scan-prefix'
        data.mkdir()
        for name in _prefix_files(project, rows):
            source = Path(name)
            source = source if source.is_absolute() else project / source
            shutil.copy2(source, data / source.name)
        analysis = prefix / 'analysis/analysis.edi'
        lines = analysis.read_text(encoding='utf-8').splitlines()
        lines = [
            line
            for line in lines
            if not line.split() or line.split()[0] != '_sequential_fit.data_dir'
        ]
        analysis.write_text(
            '\n'.join([*lines, '_sequential_fit.data_dir raw-scan-prefix']) + '\n',
            encoding='utf-8',
        )
        raw_project = edi.Project.load(prefix)
        deadline = time.monotonic() + FIT_TIMEOUT_S
        outcome = raw_project.analysis.fit(
            verbosity='off', should_cancel=lambda: time.monotonic() >= deadline
        )
        if time.monotonic() >= deadline:
            raise TimeoutError('raw scan prefix exceeded the declared fit timeout')
        with (prefix / 'analysis/results.csv').open(encoding='utf-8', newline='') as handle:
            reproduced = list(csv.DictReader(handle))
        _check_prefix_rows(rows, reproduced)
        return _raw_outcome_columns(raw_project, outcome)


def _raw_scan_rows(template: Path, project: Path, keys: list[str]) -> dict[str, dict]:
    """Read each needed file's raw result from a fresh, completed prefix of the same scan.

    The written CSV is reporting precision. A completed prefix preserves the full-precision
    predecessor chain and leaves its last raw result on the public outcome. A cancelled scan
    can return a later partial solve; a resumed scan seeds from rounded rows. Neither is a
    substitute for this fresh, uninterrupted prefix.
    """
    with (project / 'analysis/results.csv').open(encoding='utf-8', newline='') as handle:
        rows = list(csv.DictReader(handle))
    selected = {key: _results_row(project, key) for key in keys}
    needed = {rows.index(row) for row in selected.values()}
    answers = {}
    for index in sorted(needed):
        values = _prefix_outcome(template, project, rows[: index + 1])
        # Several extraction keys can select the same row: keep each alias explicit.
        for key, row in selected.items():
            if row == rows[index]:
                answers[key] = values
    return answers


def _reported(column: str, raw: dict) -> Decimal:
    """The declared two-significant-digit CSV projection, independently in decimal arithmetic."""
    value = Decimal(str(raw[column]))
    if not value.is_finite():
        raise ValueError(f'{column}: raw value is not finite')
    if column == 'fit_result.reduced_chi_square':
        if value == 0:
            return value
        return value.quantize(Decimal(1).scaleb(value.adjusted() - 1), rounding=ROUND_HALF_UP)
    base = column.removesuffix('.uncertainty')
    su = Decimal(str(raw.get(base + '.uncertainty', 0)))
    if not su.is_finite() or su < 0:
        raise ValueError(f'{column}: raw uncertainty is invalid')
    if su > 0:
        quantum = Decimal(1).scaleb(su.adjusted() - 1)
        rounded_su = su.quantize(quantum, rounding=ROUND_CEILING)
        if column.endswith('.uncertainty'):
            return rounded_su
        quantum = Decimal(1).scaleb(rounded_su.adjusted() - 1)
        return value.quantize(quantum, rounding=ROUND_HALF_UP)
    return value


def _deviations(name: str, spec: dict, measured: float) -> list[str]:
    # Negate the PASS predicate so a NaN measurement fails every bound (as crysta's runner does).
    delta = abs(measured - spec['value'])
    out = []
    compared = f'{name}: {measured} vs {spec["value"]} (|d| {delta:.3g}'
    if spec.get('tol_abs') is not None and not delta <= spec['tol_abs']:
        out.append(f'{compared} > tol_abs {spec["tol_abs"]})')
    if spec.get('tol_rel') is not None and not delta <= spec['tol_rel'] * abs(spec['value']):
        out.append(f'{compared} > tol_rel {spec["tol_rel"]})')
    if spec.get('tol_abs') is None and spec.get('tol_rel') is None and not math.isfinite(measured):
        out.append(f'{name}: {measured} is not finite')
    return out


def _measurement(
    name: str, record: dict, project: Path, raw_rows: dict
) -> tuple[float, list[str]]:
    match = RESULTS_KEY.fullmatch(name)
    if not match:
        return float(record[name]), []
    raw = raw_rows[match['key']]
    measured = raw[match['column']]
    written = Decimal(_results_row(project, match['key'])[match['column']])
    expected = _reported(match['column'], raw)
    findings = [] if written == expected else [f'{name}: reporting {written} vs {expected}']
    return measured, findings


def archived(case: Path) -> bool:
    """Whether the case keeps its project as one NeXus file, ``project.h5``, not a folder."""
    return (case / 'project.h5').is_file() and not (case / 'project').exists()


def _former_references(root: Path, pid: str, expected: dict) -> tuple[Path, dict]:
    """The fixed copy of the former model and the values of another program to compare it with.

    ``references`` in an expected.json keeps the values another program fitted with a model the
    example no longer has. Each must stand in the fixed copy's own record with the same limits.
    """
    block = expected['references']
    for name in ('engine', 'artifact', 'difference'):
        if not str(block.get(name, '')).strip():
            raise ValueError(f'references: {name} is missing')
    source = fixture_case(pid, root)
    if block.get('project') != source.relative_to(root).as_posix():
        raise ValueError(f'references: the project must be the fixed copy {source.name}')
    fixed = json.loads((source / 'expected.json').read_text(encoding='utf-8'))
    kept = {name: block[name] for name in ('quantities', 'variants') if name in block}
    if 'template' in fixed:
        kept['template'] = fixed['template']
    groups = [(kept.get('quantities', {}), fixed.get('quantities', {}))]
    for name, variant in kept.get('variants', {}).items():
        groups.append((variant['quantities'], fixed['variants'][name]['quantities']))
    for values, recorded in groups:
        for name, spec in values.items():
            if spec.get('kind') != 'reference' or spec != recorded.get(name):
                raise ValueError(f'references: {name} differs from the record of the fixed copy')
    return source, kept


def run_project(root: Path, pid: str, *, fixed: bool = False) -> list[str]:
    """Run every unit of one project; return its deviations (empty ⇒ it agrees)."""
    source = fixture_case(pid, root) if fixed else root / CLI_DIR / pid
    expected = json.loads((source / 'expected.json').read_text(encoding='utf-8'))
    deviations = _run_units(source, pid, expected)
    if 'references' in expected:
        former, kept = _former_references(root, pid, expected)
        deviations += [f'references: {line}' for line in _run_units(former, pid, kept)]
    return deviations


def _run_units(source: Path, pid: str, expected: dict) -> list[str]:
    deviations: list[str] = []
    for label, conditions, quantities, change, status in _units(expected):
        with tempfile.TemporaryDirectory(
            prefix=f'edi-cli-{pid}-', dir=os.environ.get('RUNNER_TEMP') or None
        ) as scratch:
            if archived(source):
                # A project kept as one NeXus file runs as committed: nothing edits it first.
                if conditions or change is not None or expected.get('template') is True:
                    deviations.append(f'{label}: a project.h5 case runs only as committed')
                    continue
                project = Path(scratch) / 'project.h5'
                shutil.copy2(source / 'project.h5', project)
            else:
                project = Path(scratch) / 'project'
                shutil.copytree(source / 'project', project, symlinks=True)
            if expected.get('template') is True:
                fit_template_only(project, source)
            if change is not None:
                change(project)
            declare_conditions(project, conditions)
            scan_keys = [
                match['key']
                for name in quantities
                if (match := RESULTS_KEY.fullmatch(name)) is not None
            ]
            if scan_keys:
                shutil.copytree(project, Path(scratch) / 'raw-template', symlinks=True)
                if (Path(scratch) / 'raw-template/analysis/results.csv').exists():
                    raise ValueError(
                        'raw scan verification requires a fresh input without results.csv'
                    )
            command = 'calc' if label == 'calc' else 'fit'
            argv = [sys.executable, '-m', 'edi', command, str(project), '--report', 'machine']
            argv += ['--verbosity', 'full']
            result = subprocess.run(
                argv, capture_output=True, text=True, timeout=FIT_TIMEOUT_S, check=False
            )
            if result.returncode != 0:
                deviations.append(f'{label}: rc={result.returncode}: {result.stderr[-400:]}')
                continue
            record = dict(line.split('=', 1) for line in result.stdout.splitlines() if '=' in line)
            if command == 'fit' and record.get('status') != status:
                deviations.append(f'{label}: status={record.get("status")!r}, expected {status}')
            raw_rows = (
                _raw_scan_rows(Path(scratch) / 'raw-template', project, scan_keys)
                if scan_keys
                else {}
            )
            for name, spec in quantities.items():
                try:
                    measured, reporting = _measurement(name, record, project, raw_rows)
                except (KeyError, ValueError, OSError, InvalidOperation) as exc:
                    deviations.append(f'{label}: {name}: not measured ({exc})')
                    continue
                deviations.extend(f'{label}: {line}' for line in reporting)
                deviations.extend(f'{label}: {line}' for line in _deviations(name, spec, measured))
    return deviations


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--root', type=Path, default=ROOT, help='the edi tree (default: this one)')
    parser.add_argument(
        '--project', action='append', help='run only this registered id (diagnostics)'
    )
    parser.add_argument(
        '--offline',
        action='store_true',
        help='run the offline executing projects (slow; never part of CI or pixi run verify)',
    )
    parser.add_argument('--fixed', action='store_true', help='use the fixed test inputs and pins')
    parser.add_argument('--bank', type=Path, help='write per-project elapsed seconds (TSV) here')
    parser.add_argument(
        '--settings', type=Path, metavar='PROJECT_DIR', help='print loaded_settings() as JSON'
    )
    args = parser.parse_args(argv)
    if args.settings is not None:
        print(json.dumps(loaded_settings(args.settings), indent=1, sort_keys=True))
        return 0

    root = args.root.resolve()
    try:
        projects = fixture_manifest(root)['cli'] if args.fixed else registry(root)
    except (OSError, ValueError, TypeError, KeyError, yaml.YAMLError) as exc:
        print(f'cli-projects: REFUSED — {exc}', file=sys.stderr)
        return 1
    executing = [row['id'] for row in projects if row['executing']]
    selected = offline_projects(projects) if args.offline else ci_projects(projects)
    if args.project:
        unknown = sorted(set(args.project) - set(executing))
        if unknown:
            print(f'cli-projects: REFUSED — not in the executing set: {unknown}', file=sys.stderr)
            return 1
        selected = [pid for pid in executing if pid in args.project]

    failed, timings = [], []
    for pid in selected:
        start = time.monotonic()
        try:
            deviations = (
                run_project(root, pid, fixed=True) if args.fixed else run_project(root, pid)
            )
        except (OSError, ValueError, KeyError, json.JSONDecodeError) as exc:
            deviations = [f'unrunnable: {exc}']
        elapsed = time.monotonic() - start
        timings.append((pid, elapsed))
        print(f'{"ok  " if not deviations else "FAIL"} {pid}  {elapsed:.1f} s', flush=True)
        for line in deviations:
            print(f'       {line}', flush=True)
        if deviations:
            failed.append(pid)
    if args.bank is not None:
        rows = ''.join(f'{pid}\t{elapsed:.2f}\n' for pid, elapsed in timings)
        args.bank.write_text('project\tseconds\n' + rows, encoding='utf-8')
    total = sum(elapsed for _, elapsed in timings)
    print(f'cli-projects: {len(selected) - len(failed)}/{len(selected)} agree ({total:.1f} s)')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
