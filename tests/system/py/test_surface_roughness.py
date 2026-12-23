"""The edi fit and file boundaries preserve experiment-owned roughness."""

import re
import subprocess
import sys
import warnings

import edi
import numpy as np
import pytest

from tests.fixtures.surface_roughness.project import coefficient, file_coefficient, specimen

TAG = '_surface_roughness.pitschke_a'
RANGE = r'\[0(?:\.0+)?,\s*1(?:\.0+)?\]'
VALUE = rf'{re.escape(TAG)}\s*=\s*(-[0-9.eE+-]+)'


def relevant(output):
    return [line for line in output.splitlines() if TAG in line and 'range' in line]


def observed_messages(capfd, caught):
    terminal = capfd.readouterr()
    return terminal.out + terminal.err + '\n' + '\n'.join(str(item.message) for item in caught)


def check_notice(line, value, *, reopened=False):
    assert re.search(RANGE, line), 'The message gives the physical limits of the coefficient'
    assert re.search(VALUE, line), 'The message includes the signed outside coefficient value'
    assert float(re.search(VALUE, line)[1]) == pytest.approx(value, rel=0.03), (
        'The value in the message agrees with the retained coefficient'
    )
    if reopened:
        assert 'loaded as saved' in line, 'Opening identifies the previously saved coefficient'
    else:
        assert 'bank' in line, 'The terminal fit notice identifies the fitted experiment'


@pytest.mark.parametrize('route', ['single', 'joint'])
def test_overlap_uses_one_fitted_pair_per_experiment(tmp_path, route):
    root = tmp_path / 'overlap'
    reference = specimen(root, 'overlap', route=route, alternate=True)
    loaded = edi.Project.load(root)
    result = loaded.analysis.fit()
    assert result.success, 'The overlapping phases complete one fit on the authored data'
    assert result.reduced_chi_square <= reference['max_chi_square'], (
        'The residual is within the independent observation noise'
    )
    for name in ('bank', 'second') if route == 'joint' else ('bank',):
        expected = reference['joint'][name] if route == 'joint' else reference
        bank = loaded.experiments[name]
        fitted = {
            'scale': bank.linked_structures['alpha'].scale,
            'second_scale': bank.linked_structures['beta'].scale,
            'background': bank.background[0].intensity,
            'b_iso': loaded.structures['alpha'].atom_sites[0].adp_iso,
            'a': coefficient(loaded, name),
            'b': coefficient(loaded, name, letter='b'),
        }
        for field, parameter in fitted.items():
            assert parameter.value == pytest.approx(
                reference['truth'][field], abs=expected['recovery'][field]
            ), f'The shared fit recovers the independent {field} truth in {name}'
            assert parameter.uncertainty == pytest.approx(expected['sigma'][field], rel=0.25), (
                f'The covariance has one independently constrained {field} column in {name}'
            )


@pytest.mark.parametrize(
    ('inactive', 'active', 'case'),
    [
        ('suortti', 'pitschke', 'pitschke'),
        ('pitschke', 'suortti', 'suortti'),
        ('suortti', 'none', 'smooth_free'),
        ('pitschke', 'none', 'smooth_free'),
    ],
)
def test_inactive_free_flags_survive_both_switches_without_affecting_fit(
    tmp_path, inactive, active, case
):
    root = tmp_path / 'change'
    reference = specimen(root, case)
    loaded = edi.Project.load(root)
    experiment = loaded.experiments['bank']
    experiment.surface_roughness_type = inactive
    for letter, value in [('a', 0.21), ('b', 0.06)]:
        entry = coefficient(loaded, letter=letter)
        entry.value = value
        entry.free = True
    experiment.surface_roughness_type = active
    result = loaded.analysis.fit()
    assert result.success, 'An inactive free flag does not refuse the next ordinary fit'
    assert result.reduced_chi_square <= reference['max_chi_square'], (
        'The next fit recovers the measured profile within its frozen noise'
    )
    scale = experiment.linked_structures['alpha'].scale
    assert scale.value == pytest.approx(
        reference['truth']['scale'], abs=reference['recovery']['scale']
    ), 'The next fit recovers the independent scale'
    if active != 'none':
        for letter in ('a', 'b'):
            assert coefficient(loaded, letter=letter).value == pytest.approx(
                reference['truth'][letter], abs=reference['recovery'][letter]
            ), f'The next fit recovers the visible coefficient {letter}'
    experiment.surface_roughness_type = inactive
    for letter, value in [('a', 0.21), ('b', 0.06)]:
        entry = coefficient(loaded, letter=letter)
        assert entry.free, 'Going back to the original model restores its free flag'
        assert entry.value == pytest.approx(value, rel=0, abs=0), (
            'The hidden coefficient kept its exact original value through the fit'
        )


@pytest.mark.parametrize('contribution', ['zero_scale', 'disabled'])
def test_background_calculates_without_a_contributing_phase(tmp_path, contribution):
    root = tmp_path / 'background'
    specimen(root, 'smooth')
    loaded = edi.Project.load(root)
    experiment = loaded.experiments['bank']
    # The first cubic reflection has sin(theta)=1.6/(2*5.8), below a,
    # and thus would have a negative factor at these settings.
    coefficient(loaded).value = 0.20
    link = experiment.linked_structures['alpha']
    if contribution == 'zero_scale':
        link.scale.value = 0
        link.scale.free = False
    else:
        link.enabled = False
    loaded.analysis.calculate()
    np.testing.assert_array_equal(
        np.asarray(experiment.data.intensity_calc),
        np.full(len(experiment.data.two_theta), 9.0),
    )
    link.enabled = True
    link.scale.value = 1
    with pytest.raises((ValueError, RuntimeError), match=r'(?is)(?=.*roughness)(?=.*pitschke)'):
        loaded.analysis.calculate()


def test_python_reports_fit_completion_and_reopen(tmp_path, capfd):
    root = tmp_path / 'smooth'
    reference = specimen(root, 'smooth')
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        loaded = edi.Project.load(root)
        assert not relevant(observed_messages(capfd, caught)), (
            'The authored starting values do not produce a range warning'
        )
        caught.clear()

        def during_iteration(_event):
            assert not relevant(observed_messages(capfd, caught)), (
                'A trial does not publish an outside coefficient notice'
            )

        result = loaded.fit(on_iteration=during_iteration)
    assert result.success, 'The smooth specimen reaches a successful terminal fit'
    value = coefficient(loaded).value
    assert value < 0, 'The finished fit keeps the independently constructed negative result'
    assert abs(value) <= reference['recovery']['a'], (
        'The fitted coefficient recovers the smooth truth within four errors'
    )
    (line,) = relevant(observed_messages(capfd, caught))
    check_notice(line, value)

    saved = tmp_path / 'saved'
    loaded.save_as(saved)
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        reopened = edi.Project.load(saved)
    assert coefficient(reopened).value == pytest.approx(value, rel=0.03), (
        'Reopening keeps the fitted signed value at saved precision'
    )
    (line,) = relevant(observed_messages(capfd, caught))
    check_notice(line, coefficient(reopened).value, reopened=True)


def test_cli_reports_fit_completion_and_reopen(tmp_path):
    root = tmp_path / 'smooth'
    reference = specimen(root, 'smooth')

    def command(operation, *flags):
        result = subprocess.run(
            [sys.executable, '-m', 'edi', operation, str(root), *flags],
            text=True,
            capture_output=True,
            check=False,
            timeout=30,
        )
        assert result.returncode == 0, f'The CLI {operation} succeeds with the advisory limit'
        return result

    fit = command('fit', '--report', 'machine', '--verbosity', 'full')
    assert 'status=done' in fit.stdout, 'The CLI emits a successful terminal fit record'
    (line,) = relevant(fit.stderr)
    value = file_coefficient(root)
    assert value < 0, 'The CLI saves the negative fitted value'
    assert abs(value) <= reference['recovery']['a'], (
        'The CLI coefficient is within four errors of the smooth specimen truth'
    )
    check_notice(line, value)
    reopened = command('calc', '--dry')
    (line,) = relevant(reopened.stderr)
    check_notice(line, value, reopened=True)
