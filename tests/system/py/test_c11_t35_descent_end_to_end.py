"""dispatch adapted by : formerly --descent, now analysis.edi.

All registry ids, real native dispatch, API/CLI parity and numerical pins remain asserted.

The per-strategy result pins come from the committed crysta fitting corpus. The omitted-selector
record is a labelled historical ladder regression pin, not a correctness oracle.
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from decimal import Decimal
from pathlib import Path

import edi
import pytest

from conftest import (
    calculator_load_warning,
    corpus_case_dir,
    crysta_reference_prefix,
    output_about,
)
from tests.fixtures.correlations.machine_record import without_pair_count
from tests.fixtures.engine_fit_records.selector_projection import (
    current_quantities,
    ladder_record,
)

ROOT = Path(__file__).resolve().parents[3]


@dataclass(frozen=True)
class DescentRegistry:
    default: str
    ids: tuple[str, ...]


def _crysta_registry() -> DescentRegistry:
    completed = subprocess.run(
        [str(crysta_reference_prefix() / 'bin/crysta'), 'fit', '--list-descents', '--version'],
        text=True,
        capture_output=True,
        check=True,
    )
    fields = dict(line.split('=', 1) for line in completed.stdout.splitlines() if '=' in line)
    ids = tuple(fields.get('descents', '').split(','))
    assert fields.get('record') == 'descents' and fields.get('default') in ids and all(ids), (
        'the independent crysta oracle must name a non-empty registry containing its default'
    )
    return DescentRegistry(default=fields['default'], ids=ids)


def _project_case() -> Path:
    case = corpus_case_dir('cosio-d20-s1')
    assert (case / 'expected.json').is_file(), (
        'the selector control requires the committed crysta strategy-result regression pins'
    )
    return case


def _copy_historical_tolerance(destination: Path, selected: str | None = None) -> Path:
    source = _project_case() / 'project'
    shutil.copytree(source, destination)
    analysis = destination / 'analysis/analysis.edi'
    text = analysis.read_text()
    assert '_minimizer.descent' not in text and '_minimizer.chi_square_tolerance' not in text, (
        'The corpus start must omit both controls before the gate pins historical conditions'
    )
    text += '\n_minimizer.chi_square_tolerance 1e-6\n'
    if selected is not None:
        text += f'_minimizer.descent {selected}\n'
    analysis.write_text(text)
    return destination


def _without_elapsed(record: str) -> str:
    lines = [line for line in record.splitlines() if not line.startswith('elapsed_ms=')]
    assert len(lines) + 1 == len(record.splitlines()), (
        'the real machine record must carry exactly one nondeterministic elapsed_ms field'
    )
    return '\n'.join(lines) + '\n'


def _record_fields(record: str) -> dict[str, str]:
    fields = dict(line.split('=', 1) for line in record.splitlines())
    assert fields.get('record') == 'fit' and fields.get('status') == 'done', (
        'Every way of descent reaches the minimum, as in the engine program'
    )
    return fields


def _strategy_pins(selected: str) -> dict[str, object]:
    if selected == 'ladder':
        return {}
    expected_bytes = (_project_case() / 'expected.json').read_bytes()
    expected = json.loads(expected_bytes)
    selected = canonical(selected)
    # The engine corpus and the captured receipt retain the names of their time and their values.
    variant = 'multistart-prune' if selected == 'combined' else selected.replace('_', '-')
    captured = 'fast_descent_and_ladder' if selected == 'combined' else selected
    assert variant in expected['variants'], (
        f'the independent crysta corpus must carry regression pins for {selected!r}'
    )
    return current_quantities(
        captured, expected['variants'][variant]['quantities'], expected_bytes
    )


def _run_real_cli(
    *arguments: str, project_path: Path | None = None
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'fit',
            str(project_path or _project_case() / 'project'),
            *arguments,
        ],
        cwd=ROOT,
        text=True,
        capture_output=True,
        check=False,
        timeout=30,
    )


# The machine record of crysta's pluggable descent strategies and its one descent selector.
# Collection needs the declared identifiers; execution still checks the matching SDK's registry.
DECLARED_DESCENTS = (
    'auto',
    'ladder',
    'fast_descent',
    'fast_descent_linear_snap',
    'fast_descent_guarded_linear_snap',
    'multistart_prune',
    'fast_descent_and_ladder',
    'combined',
)
CANONICAL_DESCENTS = ('fast_descent', 'ladder', 'combined')


def canonical(selected):
    return {
        'auto': 'combined',
        'fast_descent_and_ladder': 'combined',
        'multistart_prune': 'combined',
        'fast_descent_linear_snap': 'fast_descent',
        'fast_descent_guarded_linear_snap': 'fast_descent',
    }.get(selected, selected)


@pytest.mark.parametrize('selected', DECLARED_DESCENTS)
def test_each_registered_id_routes_through_cli_and_project_analysis(
    selected: str, tmp_path: Path
) -> None:
    assert _crysta_registry().ids == CANONICAL_DESCENTS, (
        'The declared descents cover the complete matching SDK registry in order'
    )
    source = _copy_historical_tolerance(tmp_path / 'project')
    project = edi.Project.load(source)
    if selected in {'fast_descent_linear_snap', 'fast_descent_guarded_linear_snap'}:
        with pytest.raises(ValueError, match='edi descent: unknown descent') as refused:
            project.analysis.descent = selected
        assert str(refused.value) == (
            f"edi descent: unknown descent '{selected}' (registered descents: "
            f'{", ".join(CANONICAL_DESCENTS)})'
        ), 'Retired native dispatches must refuse cleanly and advertise exactly the live registry'
        return
    project.analysis.descent = selected
    assert project.analysis.descent == canonical(selected), (
        'project.analysis must expose the same descent id for Python callers'
    )
    assert project.descent == canonical(selected), (
        'the Python facade must route the selection into the project model'
    )
    outcome = project.analysis.fit()
    api_record = edi.machine_report(project, outcome, edi.VerbosityEnum.COMPACT)
    api_fields = _record_fields(api_record)
    assert api_fields['descent'] == canonical(selected), (
        'the real native fit result must record the descent selected through project.analysis'
    )
    for field, pin in _strategy_pins(selected).items():
        assert float(api_fields[field]) == pin['value'], (
            f'regression pin: the real {selected!r} dispatch moved crysta corpus field '
            f'{field!r} away from its committed value'
        )

    declared = _copy_historical_tolerance(tmp_path / 'declared', selected)
    expected_warning = calculator_load_warning(declared)
    completed = _run_real_cli(
        '--dry', '--report', 'machine', '--verbosity', 'compact', project_path=declared
    )
    assert (
        completed.returncode == 0
        and output_about(completed.stderr, '_calculator.type') == expected_warning
    ), (
        f'the real CLI admits only the declared load warning for registered descent {selected!r}: '
        + completed.stdout
        + completed.stderr
    )
    cli_fields = _record_fields(completed.stdout)
    assert cli_fields['descent'] == canonical(selected), (
        ' native terminal record must carry the descent declared in the CLI project'
    )
    assert _without_elapsed(completed.stdout) == _without_elapsed(api_record), (
        'the CLI and project.analysis selections must reach the same real native dispatch '
        f'for {selected!r}'
    )


def test_historical_ladder_preserves_the_default_record_bytes_regression_pin(tmp_path) -> None:
    declared = _copy_historical_tolerance(tmp_path / 'historical-ladder', 'ladder')
    expected_warning = calculator_load_warning(declared)
    completed = _run_real_cli(
        '--dry', '--report', 'machine', '--verbosity', 'compact', project_path=declared
    )
    assert (
        completed.returncode == 0
        and output_about(completed.stderr, '_calculator.type') == expected_warning
    ), (
        'the explicit historical ladder must fit with only the declared load warning: '
        + completed.stdout
        + completed.stderr
    )
    fields = _record_fields(completed.stdout)
    assert fields['descent'] == 'ladder', (
        'The historical byte witness must retain its explicitly selected ladder policy'
    )
    corpus = json.loads((_project_case() / 'expected.json').read_text())['variants']
    for field in ('reduced_chi_square', 'rwp'):
        known = corpus['fast-descent']['quantities'][field]
        assert float(fields[field]) == pytest.approx(known['value'], abs=known['tol_abs']), (
            f'The ladder ends in the minimum the engine corpus records for {field}'
        )
    actual = _without_elapsed(without_pair_count(completed.stdout))
    expected = ladder_record()
    stop_value = re.compile(r'^stopping_value=([0-9]\.[0-9]+e-[0-9]{2})$', re.MULTILINE)
    actual_values = stop_value.findall(actual)
    expected_values = stop_value.findall(expected)
    assert len(actual_values) == len(expected_values) == 1, (
        'The ladder record must contain exactly one scientific-notation stopping value'
    )
    actual_without_value = stop_value.sub('stopping_value=', actual)
    expected_without_value = stop_value.sub('stopping_value=', expected)
    assert actual_without_value == expected_without_value, (
        'regression pin: every other deterministic line keeps its exact bytes and position'
    )
    # Linux CI: 1.848156661e-07. Standalone pin: 1.848155989e-07. Their gap is 6.72e-14.
    assert abs(Decimal(actual_values[0]) - Decimal(expected_values[0])) <= Decimal('6.72e-14'), (
        'regression pin: the stopping value must stay within the measured absolute gap'
    )


def test_omitted_selector_matches_explicit_canonical_default_and_corpus_pin(tmp_path):
    registry = _crysta_registry()
    assert registry.default == 'fast_descent', (
        'The matching engine must declare fast descent as the default'
    )
    source = _copy_historical_tolerance(tmp_path / 'omitted')
    project = edi.Project.load(source)
    assert project.analysis.descent == 'fast_descent', (
        'Omitting the declaration selects fast descent in the Python project'
    )
    project.analysis.descent = registry.default
    outcome = project.analysis.fit()
    explicit = edi.machine_report(project, outcome, edi.VerbosityEnum.COMPACT)
    completed = _run_real_cli(
        '--dry', '--report', 'machine', '--verbosity', 'compact', project_path=source
    )
    assert completed.returncode == 0 and output_about(
        completed.stderr, '_calculator.type'
    ) == calculator_load_warning(source), (
        'The omitted default must reach the real CLI with exactly its declared load warning'
    )
    assert _without_elapsed(completed.stdout) == _without_elapsed(explicit), (
        'Omitted and explicit canonical defaults must retain every deterministic API/CLI record '
        'byte'
    )
    fields = _record_fields(completed.stdout)
    assert fields['descent'] == registry.default, (
        'The omitted default must emit the canonical selector in its actual terminal record'
    )
    for field, pin in _strategy_pins(registry.default).items():
        assert float(fields[field]) == pin['value'], (
            'The omitted default must retain each independently committed engine corpus '
            'regression pin'
        )
