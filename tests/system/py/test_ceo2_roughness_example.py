"""ADR-0157 measured CeO2 acceptance on the shipped round-robin example."""

import json
import math
import shutil
from pathlib import Path

import edi

from tests.fixtures.surface_roughness.project import coefficient

EXAMPLE = Path(__file__).resolve().parents[3] / 'docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample'
OTHER_START = {'suortti': (0.25, 0.18), 'pitschke': (0.14, 0.027)}
LOWEST_PEAKS = (20.0, 38.0)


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
