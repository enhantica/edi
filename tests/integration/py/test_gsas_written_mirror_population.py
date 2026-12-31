"""GSAS-II writes the population for the native site's declared mirror orbit."""

import pickle  # noqa: S403 - this test reads its own GPX export
import re
from pathlib import Path

import edi
import pytest

from tests.fixtures.project_exports.powder import phase_text, write_project


def test_gsas_export_checks_multiplicity_at_the_written_coordinate(tmp_path):
    header, _ = phase_text(group='P n m a').split('\nNa1 ', 1)
    structure = header + '\nA Si 0.279 0.25015 0.015 c 0.75 0.013 Uiso\n'
    native = write_project(tmp_path / 'native', structure=structure)
    (native / 'analysis').mkdir()
    (native / 'analysis/analysis.edi').write_text("""_edi.schema_version 3
_fitting_mode.type single
loop_
_alias.id
_alias.parameter_unique_name
written salt.atom_site.A.fract_y
""")
    project = edi.Project.load(native)
    phase = project.structures[0]
    site = phase.atom_sites['A']
    assert site.wyckoff_letter == 'c', 'The authored orbit is the Pnma 4c mirror site'
    assert site.fract_y.value == pytest.approx(0.25015, abs=1e-10), (
        'The referenced coordinate keeps the written offset from the geometric mirror'
    )
    assert len(phase.expanded_atom_sites.fract_y) == 4, (
        'The native model uses the four positions belonging to its letter'
    )
    # The written point is 0.00015 from the mirror, but its reflected image is
    # 0.00030 away, beyond the GSAS-II coordinate comparison's 0.00020.
    try:
        gpx = Path(project.export('GSAS-II', tmp_path / 'gsas'))
    except (ValueError, RuntimeError) as error:
        message = str(error)
        assert re.search(r'(?i)\batom A\b|\bsite A\b|[\x27\x22]A[\x27\x22]', message), (
            'A refusal names the site for which GSAS-II cannot preserve its declared orbit'
        )
        assert re.search(
            r'(?i)multiplicit|occupan|population|orbit|\bcounts?\s+\d+\s+atoms\b', message
        ), 'A refusal explains why the authored population cannot be exported'
        return

    data = read_exported_phase(gpx)
    cx, _, cs, _ = data['General']['AtomPtrs']
    atom = next(row for row in data['Atoms'] if row[0] == 'A')
    assert atom[cx + 1] == pytest.approx(0.25, abs=0.000151), (
        'The written GSAS-II coordinate is still the specified Pnma 4c site'
    )
    assert atom[cs + 1] == 4, (
        'The actual GSAS-II multiplicity field agrees with the four native diffraction images'
    )
    assert atom[cx + 3] * atom[cs + 1] == pytest.approx(3), (
        'The actual GSAS-II record preserves the occupied population per cell'
    )


def read_exported_phase(path):
    with path.open('rb') as stream:
        while True:
            try:
                entry = pickle.load(stream)  # noqa: S301 - only the GPX written in this test
            except EOFError:
                break
            if entry[0][0] == 'Phases':
                assert len(entry) == 2, 'The GPX contains the single phase of the fixture'
                return entry[1][1]
    pytest.fail('The successful GSAS-II export must contain its written phase record')
