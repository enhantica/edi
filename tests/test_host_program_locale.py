# SPDX-License-Identifier: BSD-3-Clause
"""edi writes and reads the same numbers and dates in a program with another locale (ADR-0144)."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
CLI_PROJECTS = ROOT / 'tests/fixtures/projects'
# The Russian numbers and dates: a decimal comma, and no short month name that is an English one.
LOCALE = 'russian.UTF-8'
SOURCE = """LC_NUMERIC
copy "ru_RU"
END LC_NUMERIC
LC_TIME
copy "ru_RU"
END LC_TIME
"""
# The decimal sign alone, where a date that does not read would hide what is tested.
COMMA = f'import locale; locale.setlocale(locale.LC_NUMERIC, "{LOCALE}")\n'
SWITCH = COMMA + f'locale.setlocale(locale.LC_TIME, "{LOCALE}")\n'
CHECKED = SWITCH + (
    'import time\n'
    'assert locale.localeconv()["decimal_point"] == ","\n'
    'assert time.strftime("%b", (2026, 12, 24, 0, 0, 0, 3, 358, 0)) != "Dec"\n'
)


@pytest.fixture(scope='module')
def locales(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """Return a folder with the Russian locale, compiled here: a test machine need not have it."""
    folder = tmp_path_factory.mktemp('locales')
    if shutil.which('localedef') is None or not Path('/usr/share/i18n/locales/ru_RU').exists():
        pytest.skip('this machine cannot compile a locale')
    (folder / 'source').write_text(SOURCE, encoding='utf-8')
    made = subprocess.run(
        ['localedef', '-c', '-i', str(folder / 'source'), '-f', 'UTF-8', str(folder / LOCALE)],
        capture_output=True,
        text=True,
        check=False,
    )
    assert (folder / LOCALE).is_dir(), made.stderr
    return folder


def started(script: str, locales: Path, folder: Path) -> subprocess.Popen[str]:
    return subprocess.Popen(
        [sys.executable, '-W', 'ignore', '-c', script],
        cwd=folder,
        env=os.environ | {'LOCPATH': str(locales)},
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )


def finished(process: subprocess.Popen[str]) -> str:
    out, err = process.communicate(timeout=60)
    assert process.returncode == 0, err
    return out


def run(script: str, locales: Path, folder: Path) -> str:
    return finished(started(CHECKED + 'import edi\n' + script, locales, folder))


def test_a_project_is_saved_with_an_english_month_and_loads_again(
    locales: Path, tmp_path: Path
) -> None:
    shutil.copytree(CLI_PROJECTS / 'pd-neut-cwl_lbco-hrpt/project', tmp_path / 'lbco')
    run(
        'project = edi.Project.load("lbco"); project.save(); edi.Project.load("lbco")',
        locales,
        tmp_path,
    )
    text = (tmp_path / 'lbco/project.edi').read_text(encoding='utf-8')
    dates = re.findall(
        r'^_metadata\.(?:created|last_modified)\s+["\'](.+)["\']$', text, re.MULTILINE
    )
    assert len(dates) == 2
    month = '(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)'
    for date in dates:
        assert re.fullmatch(rf'\d\d {month} \d{{4}} \d\d:\d\d:\d\d', date), date


def test_the_report_writes_decimal_points(locales: Path, tmp_path: Path) -> None:
    shutil.copytree(CLI_PROJECTS / 'pd-neut-cwl_lbco-hrpt/project', tmp_path / 'lbco')
    script = COMMA + 'import edi; print(edi.Project.load("lbco").report.as_html())'
    html = finished(started(script, locales, tmp_path))
    cells = re.findall(r'<td[^>]*>([^<]*)</td>', html)
    numbers = [cell for cell in cells if re.fullmatch(r'\s*-?\d+[.,]\d+.*', cell)]
    assert numbers
    assert [cell for cell in numbers if ',' in cell] == []


def test_a_cif_keeps_its_decimals(locales: Path, tmp_path: Path) -> None:
    (tmp_path / 'nacl.cif').write_text(
        'data_nacl\n'
        '_cell_length_a 5.6402(1)\n_cell_length_b 5.6402(1)\n_cell_length_c 5.6402(1)\n'
        '_cell_angle_alpha 90\n_cell_angle_beta 90\n_cell_angle_gamma 90\n'
        "_symmetry_space_group_name_H-M 'F m -3 m'\n"
        'loop_\n_atom_site_label\n_atom_site_type_symbol\n_atom_site_fract_x\n'
        '_atom_site_fract_y\n_atom_site_fract_z\n_atom_site_U_iso_or_equiv\n'
        'Na Na 0 0 0 0.0125\nCl Cl 0.5 0.5 0.5 0.0125\n',
        encoding='utf-8',
    )
    script = (
        'cell = edi.StructureFactory.from_cif_str(open("nacl.cif").read()).cell\n'
        'print(repr(cell.length_a.value))'
    )
    assert float(run(script, locales, tmp_path)) == 5.6402


def test_measured_reflections_keep_their_decimals(locales: Path, tmp_path: Path) -> None:
    (tmp_path / 'plain.hkl').write_text(
        '1 0 0 801.25 9.75\n1 1 0 24.5 0.5\n2 0 0 512 3\n', encoding='utf-8'
    )
    script = (
        'project = edi.Project(name="crystal")\n'
        'project.experiments.add_from_data_path(name="run", data_path="plain.hkl",'
        ' radiation_probe="neutron", beam_mode="constant wavelength",'
        ' scattering_type="bragg", sample_form="single crystal")\n'
        'print(*project.experiments["run"].refln.intensity_meas)'
    )
    values = [float(word) for word in run(script, locales, tmp_path).split()]
    assert values == [801.25, 24.5, 512.0]


def test_magnetic_peaks_are_the_same_as_without_the_locale(locales: Path, tmp_path: Path) -> None:
    script = (
        'import edi\n'
        'project = edi.Project.load("cosio"); project.calculate()\n'
        'data = project.experiments[0].data\n'
        'import numpy; print(*numpy.ravel(data.component_intensities_magnetic))'
    )
    runs = []
    for name, start in (('point', ''), ('comma', COMMA)):
        shutil.copytree(
            CLI_PROJECTS / 'pd-neut-cwl_cosio-d20_2k/project', tmp_path / name / 'cosio'
        )
        runs.append(started(start + script, locales, tmp_path / name))
    point, comma = (
        [float(word) for word in finished(process).split() if word != 'nan'] for process in runs
    )
    assert max(point) > 100.0
    assert comma == point
