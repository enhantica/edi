"""A GSAS-II hold fixes the one value it names, wherever that value is kept.

Each test refines several values of a committed job and holds one of them, so the values that
stay refined follow from the hold by hand.
"""

from __future__ import annotations

import pickle  # noqa: S403 - trusted committed GSAS-II fixture
import sys
import tarfile
from io import BytesIO
from types import ModuleType

import edi
import pytest

from tests.integration.py.test_gsas_constraints_import import (
    FIXTURES,
    _load,  # noqa: PLC2701 - the same edited job
)

MAGNETIC = 'SimpleMagnetic/data/LaCaMnO3.gpx'


def _refine_widths(phase, sections):
    """Refine both sizes, both strain values, and U and V of the instrument."""
    link = phase['Histograms']['PWDR pattern']
    link['Size'][2][:] = [True, True, False]
    link['Mustrain'][2][:] = [True, False, True]
    for name in ('U', 'V'):
        sections['Instrument Parameters'][0][name][2] = True


@pytest.mark.parametrize(
    ('held', 'fixed'),
    [
        ((), set()),
        ((('Size;i', 'link'),), {'D_perp'}),
        ((('Size;a', 'link'),), {'D_par'}),
        ((('Mustrain;i', 'link'), ('Mustrain;mx', 'link')), {'strain'}),
        ((('U', 'pattern'),), {'U'}),
    ],
    ids=['none', 'equatorial-size', 'axial-size', 'strain', 'instrument'],
)
def test_gsas_hold_fixes_the_width_it_names(tmp_path, monkeypatch, held, fixed):
    rows = [('h', (1.0, name, place)) for name, place in held]
    project = _load(tmp_path, monkeypatch, rows, scope='HAP', edit=_refine_widths)
    experiment = project.experiments[0]
    widths = experiment.microstructure[experiment.linked_structures[0].structure_id]
    free = {row.basis_label: row.value.free for row in experiment.microstructure_size_coefficients}
    free['strain'] = widths.strain_gauss.free
    free['U'] = experiment.instrument_profile.broad_gauss_u.free
    free['V'] = experiment.instrument_profile.broad_gauss_v.free
    assert {name for name, refined in free.items() if not refined} == fixed, (
        'Only the held value is fixed'
    )


def test_gsas_hold_fixes_one_component_of_a_moment(tmp_path, monkeypatch):
    module = ModuleType('GSASIIobj')
    module.G2VarObj = type('G2VarObj', (), {'__module__': 'GSASIIobj'})
    monkeypatch.setitem(sys.modules, 'GSASIIobj', module)
    with tarfile.open(FIXTURES / 'gsas_published' / 'jobs.tar.gz', mode='r:gz') as archive:
        raw = archive.extractfile(MAGNETIC).read()
    source = BytesIO(raw)
    blocks, parts = {}, {}
    while (start := source.tell()) < len(raw):
        block = pickle.load(source, encoding='latin1')  # noqa: S301 - committed GPX
        blocks[block[0][0]] = block
        parts[block[0][0]] = raw[start : source.tell()]

    phase = next(
        entry[1] for entry in blocks['Phases'][1:] if entry[1]['General']['Type'] == 'magnetic'
    )
    manganese = phase['Atoms'][0]
    manganese[2] = 'M'
    variable = module.G2VarObj()
    variable.phase, variable.histogram, variable.atom = phase['ranId'], None, manganese[-1]
    variable.name = 'AMx'
    blocks['Constraints'][0][1]['Phase'].append([[1.0, variable], None, None, 'h'])
    for name in ('Phases', 'Constraints'):
        parts[name] = pickle.dumps(blocks[name], protocol=1)
    path = tmp_path / 'job.gpx'
    path.write_bytes(b''.join(parts.values()))

    moment = edi.Project.load(path).structures[0].atom_site_moment[0]
    # The site is an inversion centre, which leaves all three components of a moment free.
    assert [getattr(moment, f'crystalaxis_{axis}').free for axis in 'xyz'] == [
        False,
        True,
        True,
    ], 'Only the held component is fixed'
