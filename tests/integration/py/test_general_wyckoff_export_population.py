"""Native, FullProf and Jana jobs retain the declared population of a Pnma site."""

import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.project_exports.powder import phase_text, write_project

JANA_REFERENCE = Path(__file__).resolve().parents[2] / 'fixtures/legacy_powder_projects/jana'


@pytest.mark.parametrize('program', ['FullProf', 'Jana2020'])
def test_general_letter_at_special_coordinates_keeps_population(tmp_path, program):
    header, _ = phase_text(group='P n m a').split('\nNa1 ', 1)
    structure = header + '\nA Si 0.279 0.25 0.015 d 0.75 0.013 Uiso\n'
    source = write_project(tmp_path / 'native', structure=structure)
    native = edi.Project.load(source)
    atom = native.structures[0].atom_sites[0]
    assert atom.wyckoff_letter == 'd', (
        'The native fixture deliberately declares the general Pnma letter'
    )
    assert atom.fract_y.value == pytest.approx(0.25), (
        'The authored general-letter site is exactly on the 4c mirror'
    )
    assert population(native) == pytest.approx(6), (
        'The declared Pnma general orbit contributes eight images at occupancy 0.75'
    )

    directory = tmp_path / 'export'
    # Jana requires a free phase scale to write a measured job.
    native.experiments[0].linked_structures[0].scale.free = True
    entry = Path(native.export(program, directory))
    raw_occupancy = fullprof_occupancy(entry) if program == 'FullProf' else jana_occupancy(entry)
    assert 8 * raw_occupancy == pytest.approx(6, abs=1e-4), (
        f'{program} encodes six atoms using its general-multiplicity occupancy convention'
    )
    try:
        imported, refusal = edi.Project.load(import_entry(entry, tmp_path / 'jana-input')), ''
    except (ValueError, RuntimeError) as error:
        imported, refusal = None, str(error)
    if imported is None:
        # The file has no letter. edi reads the mirror position, and this occupancy is then above
        # its limit, which the FullProf reader takes for another way of scaling and refuses.
        assert program == 'FullProf', f'The Jana2020 job must open again: {refusal}'
        assert 'FullProf occupancy normalization' in refusal, (
            'The FullProf reader refuses the occupancy, not another part of the job'
        )
        return
    assert population(imported) == pytest.approx(6, abs=1e-4), (
        f'{program} reopens with the same occupied population per conventional Pnma cell'
    )


def population(project):
    phase = project.structures[0]
    letter = phase.atom_sites[0].wyckoff_letter
    assert letter in {'c', 'd'}, (
        'The special 4c and general 8d are the only Pnma letters this witness can acquire'
    )
    return {'c': 4, 'd': 8}[letter] * phase.atom_sites[0].occupancy.value


def fullprof_occupancy(entry):
    rows = [line.split() for line in entry.read_text().splitlines() if line.split()[:1] == ['A']]
    assert len(rows) == 1, 'The exported PCR contains one atom row for the authored site'
    return float(rows[0][6])


def jana_occupancy(entry):
    rows = [
        line
        for line in entry.with_suffix('.m40').read_text().splitlines()
        if line[:8].strip() == 'A'
    ]
    assert len(rows) == 1, 'The exported Jana m40 contains one atom row for the authored site'
    return float(rows[0][18:27])


def import_entry(entry, copy):
    if entry.suffix == '.pcr':
        return entry
    # Jana export and import accept different radiation modes. Keep the two
    # structure files byte-for-byte and supply the known readable X-ray bank.
    copy.mkdir()
    for suffix in ('.m40', '.m50'):
        shutil.copyfile(entry.with_suffix(suffix), copy / f'case{suffix}')
    for suffix in ('.m41', '.m90'):
        shutil.copyfile(JANA_REFERENCE / f'one{suffix}', copy / f'case{suffix}')
    return copy / 'case.m50'
