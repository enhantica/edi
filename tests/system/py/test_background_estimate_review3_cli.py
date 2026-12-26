"""`edi calc` writes a due estimate's curve only; `edi fit` saves the whole estimate (ADR-0040)."""

import re
import subprocess
import sys
from pathlib import Path

import edi as engine
import numpy as np
import pytest

from tests.fixtures.background_estimate.review3 import (
    KINDS,
    calculated,
    estimate_control,
    materialize,
    persisted_settings,
    rows,
    state,
)

ROOT = Path(__file__).resolve().parents[3]
CALC_BLOCK = '# --- calculated series'


def calc(source):
    command = [sys.executable, '-m', 'edi', 'calc', str(source)]
    result = subprocess.run(command, capture_output=True, text=True, timeout=3, check=False)
    assert result.returncode == 0, (
        'The ordinary calc CLI must finish: ' + result.stdout + result.stderr
    )
    return result


def own_text(source):
    """The experiment file without the block `edi calc` puts at its end."""
    return (source / 'experiments/d20.edi').read_text().partition(CALC_BLOCK)[0]


def check_only_the_curve_is_new(source, before, estimate):
    """The file keeps its background and holds the curve of the estimate Python made."""
    after = engine.Project.load(source)
    assert state(after.experiment) == before['state'], (
        'Calc must leave the saved background rows, type, basis constants and mode as they were'
    )
    assert persisted_settings(source) == before['settings'], (
        'Calc must not write what an estimate it did not save came from'
    )
    assert own_text(source) == before['text'], (
        'Calc must add the calculated curve and leave every other byte'
    )
    np.testing.assert_allclose(
        calculated(source),
        [float(format(v, '.6g')) for v in estimate['curve']],
        rtol=1e-11,
        atol=1e-8,
        err_msg='Calc must write the curve of the new estimate, to six significant digits',
    )
    after.analysis.calculate()
    assert rows(after.experiment) == estimate['rows'], (
        'The estimate is still due when the project is opened, and gives the rows calc used'
    )


def estimated(project):
    """The rows and the curve of a calculation, before a save rounds the rows."""
    experiment = project.experiment
    return {'rows': rows(experiment), 'curve': list(experiment.data.intensity_calc)}


def saved_inputs(source):
    return {
        'state': state(engine.Project.load(source).experiment),
        'settings': persisted_settings(source),
        'text': own_text(source),
    }


def background_notes(result):
    return [line for line in result.stderr.splitlines() if 'background' in line and 'd20' in line]


@pytest.mark.parametrize('kind', KINDS)
@pytest.mark.parametrize('trigger', ['initial', 'settings', 'data', 'provenance-only'])
def test_calc_keeps_the_saved_background_and_writes_the_curve_of_a_due_estimate(
    tmp_path, kind, trigger
):
    source = materialize(tmp_path / 'input', kind)
    p = engine.Project.load(source)
    p.experiment.background_estimate.use_model = 'ignore'
    p.analysis.calculate()
    p.save_as(tmp_path / 'settled')
    source = tmp_path / 'settled'
    file = source / 'experiments/d20.edi'
    text = file.read_text()
    if trigger == 'initial':
        text = (
            '\n'.join(
                line
                for line in text.splitlines()
                if not line.startswith((
                    '_background_estimate.inputs_digest',
                    '_background_estimate.points_digest',
                ))
            )
            + '\n'
        )
    elif trigger == 'settings':
        field, old, new = (
            ('n_points', '9', '11') if kind == 'line-segment' else ('max_terms', '3', '1')
        )
        text = text.replace(
            '_background_estimate.' + field + ' ' + old,
            '_background_estimate.' + field + ' ' + new,
        )
    elif trigger == 'provenance-only':
        # New requested method token, identical resolved arPLS curve and row values.
        text = text.replace(
            '_background_estimate.method arpls', '_background_estimate.method auto'
        )
    else:
        lines = text.splitlines()
        tags = []
        for index, line in enumerate(lines):
            if line == 'loop_':
                tags = []
            elif line.startswith('_data.') and len(line.split()) == 1:
                tags.append(line)
            elif '_data.intensity_meas' in tags and len(line.split()) == len(tags):
                fields = line.split()
                j = tags.index('_data.intensity_meas')
                fields[j] = format(float(fields[j]) + 125, '.17g')
                lines[index] = ' '.join(fields)
        text = '\n'.join(lines) + '\n'
    file.write_text(text)
    control = engine.Project.load(source)
    control.analysis.calculate()
    estimate = estimated(control)
    before = saved_inputs(source)
    result = calc(source)
    check_only_the_curve_is_new(source, before, estimate)
    if trigger != 'provenance-only':  # there the points in the file are the ones calc used
        assert len(background_notes(result)) == 1, (
            'Calc must say in one line that the file keeps its earlier background'
        )


@pytest.mark.parametrize(
    ('kind', 'change'),
    [
        ('polynomial', 'origin'),
        ('chebyshev', 'x_min'),
        ('chebyshev', 'x_max'),
        ('polynomial', 'type'),
        ('chebyshev', 'type'),
    ],
)
@pytest.mark.parametrize('operation', ['calc', 'fit'])
def test_both_cli_consumers_refresh_persisted_series_type_and_basis(
    tmp_path, kind, change, operation
):
    project = engine.Project.load(materialize(tmp_path / 'input', kind))
    project.experiment.background_estimate.use_model = 'ignore'
    project.analysis.calculate()
    project.save_as(tmp_path / 'saved')
    source = tmp_path / 'saved'
    file = source / 'experiments/d20.edi'
    text = file.read_text()
    target = kind
    if change == 'type':
        target = 'chebyshev' if kind == 'polynomial' else 'polynomial'
        text = text.replace('_background.type ' + kind, '_background.type ' + target)
        text = (
            '\n'.join(
                line
                for line in text.splitlines()
                if not line.startswith((
                    '_background.origin ',
                    '_background.x_min ',
                    '_background.x_max ',
                ))
            )
            + '\n'
        )
        text += (
            '_background.origin 80\n'
            if target == 'polynomial'
            else '_background.x_min 8.0953\n_background.x_max 149.7953\n'
        )
    else:
        value = {'origin': 105.25, 'x_min': 3.375, 'x_max': 160.625}[change]
        text = re.sub(
            r'(?m)^_background\.' + change + r' .*$',
            '_background.' + change + ' ' + str(value),
            text,
        )
    file.write_text(text)
    if operation == 'fit':
        structure = source / 'structures/cosio.edi'
        structure.write_text(re.sub(r'(?m)^(_cell.length_a \S+)$', r'\1()', structure.read_text()))
    control = engine.Project.load(source)
    estimate_control(control)
    control.experiment.background_estimate.mode = 'auto'
    if operation == 'fit':
        # The normalized reference must itself have current Auto provenance.
        control.analysis.calculate()
        control.fit()
    else:
        control.analysis.calculate()
    estimate = estimated(control)
    control.save_as(tmp_path / 'expected')
    before = saved_inputs(source)
    command = [sys.executable, '-m', 'edi', operation, str(source)]
    completed = subprocess.run(command, capture_output=True, text=True, timeout=3, check=False)
    assert completed.returncode == 0, (
        'Both ordinary CLIs must accept a legitimate saved Auto type or basis change: '
        + completed.stdout
        + completed.stderr
    )
    if operation == 'calc':
        check_only_the_curve_is_new(source, before, estimate)
        assert len(background_notes(completed)) == 1, (
            'Calc must say in one line that the file keeps its earlier background'
        )
        return
    assert not background_notes(completed), 'Fit saves its estimate and has nothing to say'
    actual = engine.Project.load(source)
    expected = engine.Project.load(tmp_path / 'expected')
    assert state(actual.experiment) == state(expected.experiment), (
        'Fit must normalize the edited basis before using old coefficients'
    )
    assert persisted_settings(source) == persisted_settings(tmp_path / 'expected'), (
        'Fit must save what its estimate for the new series basis and type came from'
    )


@pytest.mark.parametrize('kind', KINDS)
def test_unchanged_manual_cli_calculation_keeps_all_background_model_inputs(tmp_path, kind):
    project = engine.Project.load(materialize(tmp_path / 'input', kind))
    project.experiment.background_estimate.mode = 'manual'
    project.analysis.calculate()
    project.save_as(tmp_path / 'saved')
    source = tmp_path / 'saved'
    before = state(engine.Project.load(source).experiment)
    settings = persisted_settings(source)
    assert not background_notes(calc(source)), 'A calculation without an estimate says nothing'
    assert state(engine.Project.load(source).experiment) == before, (
        'Calc must keep unchanged Manual background rows and constants'
    )
    assert persisted_settings(source) == settings, (
        'An unchanged Manual calculation must not invent or replace Auto provenance'
    )
