# SPDX-License-Identifier: BSD-3-Clause
"""Legacy declarations must not change the magnetic family's displacement ties.

Run with python -m pytest tests/fixtures/magnetic_family_loading/check_loader.py
--noconftest -o addopts= -q after building the native extension.
"""

import shutil
from pathlib import Path

import easydiffraction as edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
# A fixed copy: the start values of the shipped example may change.
SOURCE = ROOT / 'tests/fixtures/projects/sc-neut-cwl_cosio-heidi/project/structures/cosio_2k5.edi'
COMPONENTS = ('11', '22', '33', '12', '13', '23')
VALUES = (0.003, 0.006, 0.009, 0.001, 0.002, 0.004)


def replaced(text, old, new):
    assert text.count(old) == 1, f'The structure has one line to change: {old.strip()}'
    return text.replace(old, new)


def magnetic_text(declaration=''):
    text = SOURCE.read_text(encoding='utf-8')
    text = '\n'.join(line for line in text.splitlines() if not line.startswith('_space_group.'))
    text = replaced(text, 'data_cosio_2k5\n', 'data_cosio_2k5\n' + declaration)
    return replaced(
        text,
        'Co1 0.003() 0.003() 0.003() 0() 0() 0()',
        'Co1 0.003() 0.006() 0.009() 0.001() 0.002() 0.004()',
    )


@pytest.mark.parametrize(
    'declaration',
    [
        '',
        '_space_group.name_h_m "P n m a"\n_space_group.coord_system_code abc\n',
        '_space_group.name_h_m "P 1"\n',
        '_space_group.name_h_m "P 4/m m m"\n',
    ],
)
def test_bns_family_precedes_tensor_ties(declaration):
    structure = edi.StructureFactory.from_cif_str(magnetic_text(declaration))
    assert structure.space_group.name_h_m == 'P n m a'
    tensor = structure.atom_site_aniso[0]
    assert tuple(getattr(tensor, 'adp_' + c).value for c in COMPONENTS) == VALUES
    assert [s.wyckoff_letter for s in structure.atom_sites] == ['a', 'c', 'c', 'c', 'c', 'd']


def test_legacy_without_bns_keeps_matching_declared_family():
    text = magnetic_text('_space_group.name_h_m "P n m a"\n')
    text = '\n'.join(
        line for line in text.splitlines() if not line.startswith('_space_group_magn.')
    )
    structure = edi.StructureFactory.from_cif_str(text)
    assert structure.space_group.name_h_m == 'P n m a'
    assert structure.atom_site_aniso[0].adp_22.value == VALUES[1]


def test_missing_tensor_uses_resolved_family():
    text = magnetic_text('_space_group.name_h_m "P 1"\n')
    text = replaced(text, 'Co1 0.003() 0.006() 0.009() 0.001() 0.002() 0.004()', '')
    structure = edi.StructureFactory.from_cif_str(text)
    tensor = next(t for t in structure.atom_site_aniso if t.id == 'Co1')
    assert tuple(getattr(tensor, 'adp_' + c).value for c in COMPONENTS) == pytest.approx(
        (0.003, 0.003, 0.003, 0, 0, 0), rel=1e-14, abs=1e-16
    )


def test_inconsistent_bns_transform_still_refuses():
    text = magnetic_text('_space_group.name_h_m "P n m a"\n')
    text += '\n_space_group_magn.transform_BNS_Pp_abc a,c,b;0,0,0\n'
    with pytest.raises(ValueError, match='BNS transform does not map'):
        edi.StructureFactory.from_cif_str(text)


def test_operators_without_table_family_still_refuse_anisotropy():
    text = magnetic_text('_space_group.name_h_m "P n m a"\n')
    # Inversion at an origin no tabulated setting holds: the BNS number cannot create a match.
    start = text.index('2 x+1/2,-y+1/2,-z+1/2,+1')
    end = text.index('\nloop_', start)
    text = text[:start] + '2 -x+1/3,-y,-z,+1\n' + text[end:]
    with pytest.raises(ValueError, match='cannot be anisotropic'):
        edi.StructureFactory.from_cif_str(text)


def test_legacy_project_calculates_and_round_trips(tmp_path):
    original = edi.Project.load(SOURCE.parents[1])
    original.calculate()
    expected = [list(bank.refln.intensity_calc) for bank in original.experiments]
    source = tmp_path / 'legacy'
    shutil.copytree(SOURCE.parents[1], source)
    (source / 'structures' / SOURCE.name).write_text(
        replaced(
            magnetic_text('_space_group.name_h_m "P 1"\n'),
            'Co1 0.003() 0.006() 0.009() 0.001() 0.002() 0.004()',
            'Co1 0.003() 0.003() 0.003() 0() 0() 0()',
        ),
        encoding='utf-8',
    )
    project = edi.Project.load(source)
    project.calculate()
    assert [list(bank.refln.intensity_calc) for bank in project.experiments] == expected
    project.save_as(tmp_path / 'saved')
    saved = (tmp_path / 'saved/structures' / SOURCE.name).read_text(encoding='utf-8')
    assert '_space_group.name_h_m' not in saved
    reopened = edi.Project.load(tmp_path / 'saved')
    reopened.calculate()
    assert [list(bank.refln.intensity_calc) for bank in reopened.experiments] == expected


@pytest.mark.parametrize('change', ['add', 'assign', 'remove', 'delete', 'clear'])
def test_refused_moment_membership_keeps_the_live_rows(change: str) -> None:
    structure = edi.StructureFactory.from_cif_path(SOURCE)
    moments = structure.atom_site_moment
    first, second = moments
    original_x = first.crystalaxis_x
    original_value = original_x.value

    if change in {'add', 'assign'}:
        incoming = edi.AtomSiteMoment()
        incoming.id = first.id
        incoming.crystalaxis_y.value = float('nan')
    elif change == 'clear':
        structure.atom_sites[0].fract_x.value = float('nan')
    else:
        second.crystalaxis_y.value = float('nan')

    def mutate() -> None:
        if change == 'add':
            moments.add(incoming)
        elif change == 'assign':
            moments._assign([incoming])
        elif change == 'remove':
            moments.remove(first.id)
        elif change == 'delete':
            del moments[first.id]
        else:
            moments.clear()

    with pytest.raises(ValueError, match='value nan outside bounds'):
        mutate()

    assert moments.names == ['Co1', 'Co2']
    assert moments[0] is first
    assert moments[1] is second
    assert first.crystalaxis_x is original_x
    assert original_x.value == original_value
    original_x.value = original_value + 0.125
    assert moments[0].crystalaxis_x.value == original_value + 0.125


def test_admitted_moment_membership_keeps_and_completes_shared_handles() -> None:
    structure = edi.StructureFactory.from_cif_path(SOURCE)
    moments = structure.atom_site_moment
    first = moments['Co1']
    incoming = edi.AtomSiteMoment()
    incoming.id = 'Co2'
    incoming.crystalaxis_x = 1.0
    incoming.crystalaxis_y = 0.5

    moments.add(incoming)
    assert moments['Co1'] is first
    assert moments['Co2'] is incoming
    assert incoming.symmform == '0,My,0'
    assert incoming.crystalaxis_x.value == 0.0
    assert incoming.crystalaxis_y.value == 0.5

    moments._assign([incoming, first])
    assert moments.names == ['Co2', 'Co1']
    assert moments[0] is incoming
    assert moments[1] is first
