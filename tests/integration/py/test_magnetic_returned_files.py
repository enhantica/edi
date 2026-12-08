"""Edi's independent public file boundaries preserve the admitted magnetic field."""

import hashlib
import json
import warnings
from pathlib import Path

import edi
import numpy as np
import pytest

from tests.fixtures.magnetic_pnma import reference

ROOT = Path(__file__).resolve().parents[2] / 'fixtures/magnetic_k_set'


def project_input(folder, name, *, binding=None, expression=None):
    structure = (ROOT / 'partial' / (name + '.edi')).read_text()
    experiment = (reference.ROOT / 'experiment.edi').read_text().replace('cosio ', 'partial ')
    root = reference.project(folder, structure, experiment)
    if binding is not None:
        (root / 'analysis').mkdir()
        (root / 'analysis/analysis.edi').write_text(
            'loop_\n_alias.id\n_alias.parameter_unique_name\n'
            f'candidate partial.iso_magneticmode.{binding}.value\n'
            'neighbour partial.cell.length_a\n'
            f'loop_\n_constraint.expression\n"{expression}"\n'
        )
    return root


def test_returned_inputs_keep_the_independent_capture_bytes():
    for name, digest in json.loads((ROOT / 'returned-hashes.json').read_text()).items():
        assert hashlib.sha256((ROOT / name).read_bytes()).hexdigest() == digest, (
            'Edi reads the same independently generated inputs without a sibling checkout'
        )


@pytest.mark.parametrize('name', ['pure', 'mixed'])
def test_partial_family_survives_two_edi_reloads_without_held_handles(tmp_path, name):
    project = edi.Project.load(project_input(tmp_path / 'input', name))
    previous = None
    for index in range(2):
        modes = [
            parameter
            for parameter in project.structure.parameters
            if parameter.name == 'value' and parameter.units == 'bohr_magnetons'
        ]
        assert len(modes) == 9, (
            'Edi exposes only the nine free columns of the square stored family'
        )
        moments = np.array([
            [getattr(row, 'crystalaxis_' + axis).value for axis in 'xyz']
            for row in project.structure.atom_site_moment
        ])
        assert moments[:, 2] == pytest.approx([1.8, -0.6, 0.6, -1.8]), (
            'Both reloads retain the independently defined two-wave moment field'
        )
        target = tmp_path / f'saved-{index}'
        project.save_as(target)
        saved = next((target / 'structures').glob('*.edi')).read_bytes()
        if previous is not None:
            assert saved == previous, 'The adapted family is byte-stable on its second native save'
        previous = saved
        project = edi.Project.load(target)


def test_edi_relation_cannot_address_a_held_column(tmp_path):
    cases = (
        ('pure', 2, 'candidate = 1.3', 'selection_held_binding'),
        ('pure', 2, 'neighbour = candidate', 'selection_held_binding'),
        ('pure', 13, 'candidate = 1.3', 'selection_binding_unknown'),
        ('mixed', 1, 'candidate = 1.3', 'selection_family_binding'),
    )
    problems = []
    for index, (family, column, expression, diagnostic) in enumerate(cases):
        root = project_input(tmp_path / str(index), family, binding=column, expression=expression)
        source = root / 'analysis/analysis.edi'
        before = source.read_bytes()
        try:
            edi.Project.load(root)
        except (ValueError, RuntimeError) as error:
            if diagnostic not in str(error):
                problems.append((family, column, expression, diagnostic, str(error)))
        else:
            problems.append((family, column, expression, diagnostic, 'admitted'))
        assert source.read_bytes() == before, (
            'A refused source or target does not rewrite the relation'
        )

    root = project_input(
        tmp_path / 'pure-neighbour', 'pure', binding=3, expression='candidate = 1.3'
    )
    project = edi.Project.load(root)
    for index in range(2):
        destination = tmp_path / f'reopened-neighbour-{index}'
        project.save_as(destination)
        project = edi.Project.load(destination)
        kept = (destination / 'analysis/analysis.edi').read_text()
        assert 'partial.iso_magneticmode.3.value' in kept, (
            'The adjacent pure id remains bound through both reopens'
        )
    assert problems == [], 'Load identifies each held, unknown or ambiguous adapted column'


@pytest.mark.parametrize(
    ('name', 'expected'),
    [
        ('SrCo2Fe16O27.mcif', (0, 0.3894 * 10.20939, -0.0591 * 32.75442)),
        ('SrCo2Fe16O27_Magnetic_0.cif', (0, 3.97574, -1.93582)),
    ],
)
def test_edi_reads_published_gsas_moment_units_once(name, expected):
    with warnings.catch_warnings(record=True):
        structure = edi.StructureFactory.from_cif_path(ROOT / 'in5078' / name)
    moment = structure.atom_site_moment['Fe1']
    actual = tuple(getattr(moment, 'crystalaxis_' + axis).value for axis in 'xyz')
    assert actual[0] == expected[0], 'The published zero x moment stays exactly zero'
    # The writer rounds fixed values to six significant digits.
    # Both nonzero components have magnitude between one and ten Bohr magnetons.
    assert actual[1:] == pytest.approx(expected[1:], abs=5e-6, rel=0), (
        'Legacy GSAS moments scale once and modern moments retain their published units '
        'within half a unit in the last written digit'
    )
