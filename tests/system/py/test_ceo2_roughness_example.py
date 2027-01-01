"""Surface roughness of the measured CeO2 on the shipped round-robin example."""

import json
import math
import re
import shutil
import subprocess
import sys
from decimal import Decimal
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.surface_roughness.project import coefficient, standalone_command
from tests.fixtures.tutorial_cases.pins import machine_values

EXAMPLE = (
    Path(__file__).resolve().parents[3]
    / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin_sample'
)
OTHER_START = {'suortti': (0.25, 0.18), 'pitschke': (0.14, 0.027)}
LOWEST_PEAKS = (20.0, 38.0)
FAST_ANALYSIS = (
    Path(__file__).resolve().parents[2] / 'fixtures/surface_roughness/ceo2-fast-analysis.edi'
)


def load(root):
    example = shutil.copytree(EXAMPLE, root)
    return edi.Project.load(example / 'project')


def fit(project):
    fit_result = project.analysis.fit()
    assert fit_result.success, 'The measured CeO2 fit reaches a successful terminal objective'
    return fit_result


def displacements(project):
    phase = project.structures['broadened']
    return {element: phase.atom_sites[element].adp_iso for element in ('Ce', 'O')}


def record(result):
    return {
        'reduced_chi_square': result.reduced_chi_square,
        'parameters': {
            name: {'value': value, 'uncertainty': result.uncertainty.get(name)}
            for name, value in result.values.items()
        },
        'correlations': [
            [pair.parameter_unique_name_i, pair.parameter_unique_name_j, pair.correlation]
            for pair in result.correlations
        ],
    }


def run_command(prefix, *arguments):
    run = subprocess.run(
        [*prefix, *map(str, arguments)],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert run.returncode == 0, run.stderr
    return run.stdout


def check_published_example(root, shipped, start, model):
    saved = root / 'saved'
    shipped.save_as(saved)
    reopened = edi.Project.load(saved)
    assert reopened.experiments['sample'].surface_roughness_type == model
    for letter in ('a', 'b'):
        fitted = coefficient(shipped, 'sample', letter=letter)
        stored = coefficient(reopened, 'sample', letter=letter)
        assert stored.free
        assert stored.value == pytest.approx(fitted.value, abs=1e-5, rel=0)
        assert stored.uncertainty == pytest.approx(fitted.uncertainty, rel=0.03)
    cif = saved / 'reports/sample.cif'
    reopened.report.save_cif(cif)
    blocks = gemmi.cif.read_file(str(cif))
    (experiment,) = [block for block in blocks if block.find_value('_edi_surface_roughness.type')]
    assert gemmi.cif.as_string(experiment.find_value('_edi_surface_roughness.type')) == model
    for letter in ('a', 'b'):
        tag = f'_edi_surface_roughness.{model}_{letter}'
        printed = re.fullmatch(r'(-?\d+(?:\.\d+)?)\((\d+)\)', experiment.find_value(tag))
        assert printed, 'The CIF reports the fitted roughness coefficient with its uncertainty'
        value = Decimal(printed[1])
        place = Decimal(1).scaleb(value.as_tuple().exponent)
        uncertainty = Decimal(printed[2]) * place
        stored = coefficient(reopened, 'sample', letter=letter)
        assert abs(Decimal(str(stored.value)) - value) <= place / 2, (
            'The CIF coefficient agrees with the native value at its reported IUCr precision'
        )
        assert (value * Decimal(str(stored.value))) > 0, (
            'The report preserves the sign of this nonzero fitted coefficient'
        )
        assert abs(Decimal(str(stored.uncertainty)) - uncertainty) <= place / 2, (
            'The CIF uncertainty agrees with the native value at its reported IUCr precision'
        )
    run_command([sys.executable, '-m', 'edi'], 'undo', saved)
    restored = edi.Project.load(saved)
    for letter, expected in zip(('a', 'b'), start, strict=True):
        parameter = coefficient(restored, 'sample', letter=letter)
        assert parameter.free
        assert parameter.value == pytest.approx(expected, abs=1e-10, rel=0), (
            'Undo of the published fit restores the authored roughness start'
        )


def check_cli_example(root):
    expected = json.loads((EXAMPLE / 'expected.json').read_text())['quantities']
    entries = [('module', [sys.executable, '-m', 'edi']), ('standalone', standalone_command())]
    for entry, prefix in entries:
        for descent in ('shipped', 'fast'):
            location = root / f'{entry}-{descent}'
            shutil.copytree(EXAMPLE / 'project', location)
            if descent == 'fast':
                shutil.copyfile(FAST_ANALYSIS, location / 'analysis/analysis.edi')
            text = run_command(
                prefix, 'fit', location, '--dry', '--report', 'machine', '--verbosity', 'full'
            )
            result = machine_values(text)
            assert result['status'] == 'done'
            assert result['descent'] == 'fast_descent'
            for name in ('reduced_chi_square', 'param.Ce.adp_iso.value', 'param.O.adp_iso.value'):
                witness = expected[name]
                assert float(result[name]) == pytest.approx(
                    witness['value'], abs=witness['tol_abs'], rel=0
                ), f'{entry} and {descent} agree with the recorded regression run for {name}'


def test_shipped_ceo2_keeps_positive_displacements_and_improves_same_data_fit(tmp_path):
    shipped = load(tmp_path / 'shipped')
    model = shipped.experiments['sample'].surface_roughness_type
    assert model in OTHER_START, 'The shipped example declares a physical roughness model'
    for name in ('a', 'b'):
        assert coefficient(shipped, 'sample', letter=name).free, (
            'The shipped example fits both roughness coefficients'
        )
    for element, parameter in displacements(shipped).items():
        assert parameter.free, f'The shipped example fits the {element} displacement'

    original = tuple(coefficient(shipped, 'sample', letter=name).value for name in ('a', 'b'))
    plain = load(tmp_path / 'plain')
    for name in ('a', 'b'):
        parameter = coefficient(plain, 'sample', letter=name)
        parameter.free = False
        parameter.value = 0

    other = load(tmp_path / 'other-start')
    alternate = OTHER_START[model]
    declared = tuple(coefficient(other, 'sample', letter=name).value for name in ('a', 'b'))
    if alternate == declared:
        alternate = (alternate[0] / 2, alternate[1])
    for name, value in zip(('a', 'b'), alternate, strict=True):
        coefficient(other, 'sample', letter=name).value = value

    narrowed = load(tmp_path / 'shortened')
    narrowed.experiments['sample'].excluded_regions = [LOWEST_PEAKS]
    measured = {
        label: fit(project)
        for label, project in [
            ('plain', plain),
            ('shipped', shipped),
            ('other_start', other),
            ('shortened', narrowed),
        ]
    }
    evidence = {label: record(result) for label, result in measured.items()}
    sensitive = []
    for element, full in displacements(shipped).items():
        short = displacements(narrowed)[element]
        if full.value * short.value <= 0 or (
            full.uncertainty is not None
            and short.uncertainty is not None
            and abs(full.value - short.value) > 3 * math.hypot(full.uncertainty, short.uncertainty)
        ):
            sensitive.append(element)
    evidence['range_sensitive_displacements'] = sensitive
    (tmp_path / 'ceo2-fit-record.json').write_text(
        json.dumps(evidence, indent=2), encoding='utf-8'
    )
    for element, parameter in displacements(shipped).items():
        assert parameter.value > 0, f'The fitted {element} displacement is positive'
    assert measured['shipped'].reduced_chi_square <= measured['plain'].reduced_chi_square, (
        'Adding roughness does not worsen the same-data reduced chi square'
    )
    assert measured['shipped'].reduced_chi_square <= (
        measured['other_start'].reduced_chi_square + 1e-6
    ), 'The example ships the start with the better measured objective'
    for name in ('a', 'b'):
        parameter = coefficient(shipped, 'sample', letter=name)
        assert parameter.uncertainty is not None, (
            'The shipped fit records an uncertainty for each coefficient'
        )
    assert any(
        f'{model}_a' in pair.parameter_unique_name_i
        or f'{model}_a' in pair.parameter_unique_name_j
        for pair in measured['shipped'].correlations
    ), 'The shipped fit records correlations with its roughness parameters'

    check_published_example(tmp_path, shipped, original, model)
    check_cli_example(tmp_path)
