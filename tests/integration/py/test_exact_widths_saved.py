"""Peak widths that would not calculate once rounded are kept exactly by every save (ADR-0092)."""

import math
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

EXAMPLE = (
    Path(__file__).resolve().parents[3]
    / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin/project'
)
# A fit of the CeO2 standard of this example. At its last reflection the squared width is a small
# difference of large terms, and it turns negative when the three are cut at their uncertainties.
WIDTHS = {
    'broad_gauss_u': (-0.0004377529700376052, 0.000023),
    'broad_gauss_v': (0.0009830427612604626, 0.000076),
    'broad_gauss_w': (0.0008842087200011039, 0.000031),
}
VALUES = {name: value for name, (value, _) in WIDTHS.items()}


def squared_width(u, v, w):
    """Evaluate the Caglioti formula at 622, the last reflection, for the second wavelength."""
    theta = math.asin(1.5444 * math.sqrt(6**2 + 2**2 + 2**2) / (2 * 5.41153))
    return u * math.tan(theta) ** 2 + v * math.tan(theta) + w


@pytest.fixture
def standard(tmp_path):
    """Write the standard alone, with every tenth point and its fitted widths."""
    root = shutil.copytree(EXAMPLE, tmp_path / 'project')
    (root / 'experiments/sample.edi').unlink()
    path = root / 'experiments/standard.edi'
    head, data = path.read_text().split('_data.intensity_meas_su\n')
    for name, (value, uncertainty) in WIDTHS.items():
        head, count = re.subn(
            rf'(?m)^(_instrument_profile\.{name}) .*$', rf'\g<1> {value!r}({uncertainty:f})', head
        )
        assert count == 1, f'The example states {name} once'
    points = data.splitlines(keepends=True)[::10]
    path.write_text(head + '_data.intensity_meas_su\n' + ''.join(points))
    return root


def check(path):
    opened = edi.Project.load(path)
    profile = opened.experiments['standard'].instrument_profile
    kept = {name: getattr(profile, name).value for name in WIDTHS}
    assert kept == VALUES, 'A width the calculation needs exactly is saved exactly'
    opened.analysis.calculate()
    return opened


def test_the_widths_do_not_calculate_when_cut_at_their_uncertainty():
    """The specimen needs its digits."""
    cut = [
        round(value, 1 - math.floor(math.log10(uncertainty)))
        for value, uncertainty in WIDTHS.values()
    ]
    assert squared_width(*VALUES.values()) > 0, 'The fitted peak has a width'
    assert squared_width(*cut) < 0, 'The one with cut digits has none'


@pytest.mark.parametrize('name', ['folder', 'archive.zip', 'archive.h5'])
def test_a_save_elsewhere_keeps_the_widths(standard, tmp_path, name):
    edi.Project.load(standard).save_as(tmp_path / name)
    check(tmp_path / name)


def test_a_second_save_says_the_same(standard, tmp_path):
    edi.Project.load(standard).save_as(tmp_path / 'first')
    check(tmp_path / 'first').save_as(tmp_path / 'second')
    first, second = (
        re.findall(
            r'(?m)^_instrument_profile\..*$',
            (tmp_path / name / 'experiments/standard.edi').read_text(),
        )
        for name in ('first', 'second')
    )
    assert first == second, 'Opened, calculated and saved again, the profile is written the same'


def test_a_save_in_place_keeps_the_widths(standard):
    project = edi.Project.load(standard)
    project.structures['annealed'].atom_sites['Ce'].adp_iso.value = 0.25
    project.save()
    check(standard)


def test_the_command_line_keeps_the_widths(standard):
    run = subprocess.run(
        [sys.executable, '-m', 'edi', 'bonds', 'margin', standard, 'annealed', '0.3'],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert run.returncode == 0, run.stderr
    check(standard)
