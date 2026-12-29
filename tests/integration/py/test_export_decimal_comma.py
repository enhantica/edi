# SPDX-License-Identifier: BSD-3-Clause
"""Project exports and their reading do not depend on the host's decimal sign (edi ADR-0146).

A Python host can set a locale whose decimal sign is a comma. The exports run in a child process,
once as Python starts and once with such a locale, and must give the same files.
"""

from __future__ import annotations

import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.project_exports import powder, surface

ROOT = Path(__file__).resolve().parents[3]
COMMA_LOCALES = ('de_DE.UTF-8', 'de_DE.utf8', 'fr_FR.UTF-8', 'German_Germany.1252')

# Exports every project of a folder to the four programs, and reads the MAUD tie back.
CHILD = r"""
import json, locale, sys
from pathlib import Path
from edi import Project

source, target, name = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
if name:
    locale.setlocale(locale.LC_NUMERIC, name)
    assert locale.localeconv()['decimal_point'] == ','
seen = {}
for folder in sorted(source.iterdir()):
    for program in ('GSAS-II', 'TOPAS', 'MAUD', 'Jana2020'):
        try:
            Project.load(folder).export(program, target / f'{folder.name}-{program}')
            seen[f'{folder.name} {program}'] = 'written'
        except Exception as error:
            seen[f'{folder.name} {program}'] = str(error)
read = Project.load(target / 'tied-MAUD/project.par')
(structure,) = list(read.structures)
seen['uiso'] = {str(one.id): one.adp_iso.value for one in structure.atom_sites}
seen['relations'] = [str(one.expression) for one in read.analysis.constraints]
print('RESULT' + json.dumps(seen))
"""


def _segments(mode, background, **overrides):
    text = powder.experiment_text(
        mode,
        links='salt 0.4()',
        background=background,
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
            '_instrument_profile.broad_lorentz_z': 0,
            **overrides,
        },
    )
    return text.replace('_background.order', '_background.position').replace(
        '_background.coef', '_background.intensity'
    )


def _projects(folder: Path) -> Path:
    tube = {
        '_instrument_profile.broad_lorentz_x': 0,
        '_instrument.setup_polarization_coefficient': 0.5,
    }
    flat = _segments('neutron', '1 20 20\n2 90 20')
    powder.write_project(folder / 'flat', 'neutron', experiment=flat)
    sloped = _segments('xray', '1 20 20.4\n2 90 22.9', **tube)
    powder.write_project(folder / 'sloped', 'xray', experiment=sloped)
    tied = powder.experiment_text(
        'xray',
        links='salt 0.4()',
        background='1 0 10',
        overrides={**tube, '_instrument_profile.broad_lorentz_z': 0},
    )
    free = re.sub(r'(?m)^(Na1 .* )([0-9.]+) Uiso', r'\g<1>\g<2>() Uiso', powder.phase_text())
    powder.write_project(folder / 'tied', 'xray', experiment=tied, structure=free)
    surface.constrain(
        folder / 'tied',
        'salt.atom_site.Cl1.adp_iso',
        'salt.atom_site.Na1.adp_iso',
        'target = 1.5*source + 0.0035',
    )
    return folder


def _run(source: Path, target: Path, name: str, environment: dict[str, str]):
    done = subprocess.run(
        [sys.executable, '-c', CHILD, str(source), str(target), name],
        cwd=ROOT,
        env={**os.environ, **environment},
        capture_output=True,
        text=True,
        encoding='utf-8',
        check=False,
    )
    assert done.returncode == 0, (
        'The child must complete all exports and the MAUD tie readback: ' + done.stderr
    )
    return json.loads(done.stdout.split('RESULT', 1)[1])


def _comma_locale(folder: Path) -> tuple[str, dict[str, str]]:
    """A locale with a decimal comma: made here where `localedef` is at hand, else the system's."""
    if sys.platform == 'linux' and (tool := shutil.which('localedef')):
        (folder / 'comma.src').write_text(
            'LC_NUMERIC\ndecimal_point "<U002C>"\nthousands_sep ""\ngrouping -1\nEND LC_NUMERIC\n'
        )
        (folder / 'locales').mkdir()
        subprocess.run(
            [tool, '-c', '-i', str(folder / 'comma.src'), str(folder / 'locales/comma')],
            capture_output=True,
            check=False,
        )
        if (folder / 'locales/comma/LC_NUMERIC').exists():
            return 'comma', {'LOCPATH': str(folder / 'locales')}
    probe = 'import locale, sys; locale.setlocale(locale.LC_NUMERIC, sys.argv[1])'
    for name in COMMA_LOCALES:
        command = [sys.executable, '-c', probe, name]
        if subprocess.run(command, capture_output=True, check=False).returncode == 0:
            return name, {}
    if sys.platform == 'linux' and os.environ.get('GITHUB_ACTIONS') == 'true':
        pytest.fail('The Linux CI locale regression needs a working decimal-comma locale')
    pytest.skip('this system has no locale with a decimal comma and no way to make one')


def test_exports_are_the_same_where_the_decimal_sign_is_a_comma(tmp_path):
    source = _projects(tmp_path / 'source')
    name, environment = _comma_locale(tmp_path)
    plain = _run(source, tmp_path / 'plain', '', {})
    comma = _run(source, tmp_path / 'comma', name, environment)

    assert comma == plain, 'Changing the numeric locale preserves the export and readback results'
    written = {key for key, value in plain.items() if value == 'written'}
    assert {
        'flat Jana2020',
        'flat TOPAS',
        'flat GSAS-II',
        'sloped MAUD',
        'tied MAUD',
    } <= written, 'The comparison must include successful jobs from all four exporters'
    assert powder.snapshot(tmp_path / 'comma') == powder.snapshot(tmp_path / 'plain'), (
        'Every emitted file is byte-identical across the two numeric locales'
    )

    # Jana's constant term of a flat background of 20 is 20 times the root of 2.
    lines = (tmp_path / 'comma/flat-Jana2020/project.m41').read_text(encoding='utf-8').splitlines()
    first = lines[lines.index('# Background parameters') + 1][:9]
    assert float(first) == pytest.approx(20 * math.sqrt(2), rel=1e-6), (
        'Jana writes the normalized Legendre coefficient for the flat background'
    )
    notes = (tmp_path / 'comma/flat-Jana2020/export_notes.txt').read_text(encoding='utf-8')
    rms = re.search(r'differs by (\S+) \S+ rms', notes)
    assert rms and float(rms[1]) < 1e-3, 'The notes report the small flat-background RMS error'

    _assert_maud_readback(comma)


def _assert_maud_readback(readback):
    # MAUD holds B = 8 pi^2 U, so B(Cl) = 1.5 B(Na) + 8 pi^2 0.0035.
    sodium = readback['uiso']['Na1']
    chlorine = 1.5 * sodium + 8 * math.pi**2 * 0.0035
    assert readback['uiso']['Cl1'] == pytest.approx(chlorine, rel=1e-6), (
        'The MAUD import retains the follower displacement in the authored relation'
    )
    (relation,) = readback['relations']
    number = r'\d+(?:\.\d+)?(?:[eE][+-]?\d+)?'
    affine = re.fullmatch(rf'\w+\s*=\s*({number})\s*\*\s*\w+\s*\+\s*({number})', relation)
    assert affine, 'The MAUD readback gives a leader, multiplier and additive offset'
    factor, offset = map(float, affine.groups())
    assert [factor, factor * sodium + offset] == pytest.approx([1.5, chlorine], rel=1e-6), (
        'The MAUD readback keeps the noninteger slope and the follower value at the leader start'
    )
