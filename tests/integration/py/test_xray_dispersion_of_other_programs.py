# SPDX-License-Identifier: BSD-3-Clause
"""f' and f'' of X-rays that a GSAS project or a Jana job holds: the same as edi's, or said so.

GSAS's values for the tubes are those in the project's own records. The record layouts are the GSAS
manual's (IRAD, FFANS, XF1), and the Jana98 manual's (table 9).
"""

import re
import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECTS = ROOT / 'tests/fixtures/legacy_powder_projects'
NO_VALUES = {'CA': (0, 0), 'P': (0, 0), 'F': (0, 0), 'O': (0, 0)}
CU_K_ALPHA = {'CA': (0.364, 1.286), 'P': (0.296, 0.434), 'F': (0.073, 0.053), 'O': (0.049, 0.032)}


def _gsas(tmp_path, capfd, irad, own=None, *, flags='NN', calcium='CA'):
    text = (
        (PROJECTS / 'gsas/one.exp')
        .read_text(encoding='utf-8')
        .replace('A  CA   ', f'A  {calcium:<5}')
    )
    text, count = re.subn(r'(HST  1 IRAD ) *\d+ *', lambda m: f'{m[1]}{irad:5d}'.ljust(80), text)
    assert count == 1, 'one record of the project names the tube'
    records = ''.join(
        f'HST  1FFANS{i}  {atom:<8}{real:10.3f}{imaginary:10.3f}   {flags}    0'.ljust(80) + '\n'
        for i, (atom, (real, imaginary)) in enumerate((own or {}).items(), 1)
    )
    shutil.copytree(PROJECTS / 'gsas', tmp_path / 'gsas')
    (tmp_path / 'gsas/one.exp').write_text(
        text.replace('HST  1 IRAD', records + 'HST  1 IRAD'), encoding='utf-8'
    )
    capfd.readouterr()
    edi.Project.load(str(tmp_path / 'gsas/one.exp'))
    return capfd.readouterr().err


def _jana(tmp_path, capfd, atom):
    text = (PROJECTS / 'jana/one.m50').read_text(encoding='utf-8')
    assert text.count('atom Si\n') == 1, 'the job holds one Si atom type'
    shutil.copytree(PROJECTS / 'jana', tmp_path / 'jana')
    (tmp_path / 'jana/one.m50').write_text(
        text.replace('atom Si\n', f'atom Si{atom}\n'), encoding='utf-8'
    )
    capfd.readouterr()
    edi.Project.load(str(tmp_path / 'jana/one.m50'))
    return capfd.readouterr().err


def test_the_values_of_the_right_tube_need_no_word(tmp_path, capfd) -> None:
    assert "f''" not in _gsas(tmp_path, capfd, 3), 'the values of the right tube need no note'


def test_the_values_of_another_tube_are_named(tmp_path, capfd) -> None:
    said = _gsas(tmp_path, capfd, 1)  # chromium, and the pattern is of copper
    assert "for Ca f' = -0.20 and f'' = 2.51 in GSAS" in said, (
        'the note names the element and the values of the project'
    )
    assert 'IRAD 1' in said, 'the note names the tube of the project'


def test_a_project_without_values_says_what_gsas_leaves_out(tmp_path, capfd) -> None:
    said = _gsas(tmp_path, capfd, 0, NO_VALUES)
    largest = (
        r"the largest difference is for Ca f' = 0\.00 and f'' = 0\.00 in GSAS, "
        r'(\S+) and (\S+) in EasyDiffraction, (\d+) % of .* at 2θ = 20\.000°'
    )
    shares = re.findall(largest, said)
    assert len(shares) == 1, 'one note tells the largest difference'
    real, imaginary, share = (float(value) for value in shares[0])
    # Two tables of f' differ by a few hundredths: 0.364 and 1.286 stand in International Tables C.
    assert (real, imaginary) == pytest.approx((0.364, 1.286), abs=0.03), (
        "the note gives EasyDiffraction's f' and f'' of calcium"
    )
    # At 20 degrees f0 = 16.9 (International Tables C, table 6.1.1.4). GSAS has f0^2 alone.
    whole = (16.9 + real) ** 2 + imaginary**2
    assert share == round(100 * (1 - 16.9**2 / whole)), (
        "the note says how much intensity GSAS leaves out without f' and f''"
    )


def test_own_values_like_those_of_the_table_are_named_once(tmp_path, capfd) -> None:
    said = _gsas(tmp_path, capfd, 0, CU_K_ALPHA)
    assert said.count('FFANS') == 1, "the project's own values are named in one note"
    assert re.search(r"for Ca f' = 0\.36 and f'' = 1\.29 in GSAS, .* 0\.\d % of", said), (
        'the note names the element that differs most and a share below one percent'
    )


@pytest.mark.parametrize(('calcium', 'name'), [('CA', 'Ca'), ('CA+2', 'Ca2+')])
def test_other_own_values_are_refused(tmp_path, capfd, calcium, name) -> None:
    own = {atom: values for atom, values in CU_K_ALPHA.items() if atom != 'CA'} | {
        calcium: (-3.0, 1.3)
    }
    with pytest.raises(
        edi.IoError, match=rf"FFANS.*for {re.escape(name)} f' = -3\.00 and f'' = 1\.30 in GSAS"
    ):
        _gsas(tmp_path, capfd, 0, own, calcium=calcium)


def test_a_fitted_value_is_refused(tmp_path, capfd) -> None:
    with pytest.raises(edi.IoError, match=r"a refined f' or f'' of Ca is not read"):
        _gsas(tmp_path, capfd, 0, CU_K_ALPHA, flags='YN')


def test_the_values_of_an_atom_no_phase_has_do_not_matter(tmp_path, capfd) -> None:
    assert 'for U' not in _gsas(tmp_path, capfd, 0, CU_K_ALPHA | {'U': (-20, 5)}), (
        'an atom type of no phase needs no note'
    )


@pytest.mark.parametrize(
    'atom',
    [
        '',
        ' atradius 1.17 color 254003000',
        ' atradius 1.17 color 254003000 donor 1 acceptor 1',  # Jana2020
        '\natweight 28.086 atradius 3\nf\' 0.244 f" 0.330\nfneutron 4.149',
        "\nf' 0.244",
    ],
)
def test_a_jana_atom_type_with_the_tables_values_needs_no_word(tmp_path, capfd, atom) -> None:
    said = _jana(tmp_path, capfd, atom)
    assert 'does not know' not in said, "a job with the table's values holds nothing unknown"
    assert "f'" not in said, "a job with the table's values needs no note"


def test_values_of_a_jana_atom_type_within_the_limit_are_named(tmp_path, capfd) -> None:
    said = _jana(tmp_path, capfd, '\nf\' 0.29 f" 0.33')
    assert re.search(
        r"The job gives f' .* for Si f' = 0\.29 and f'' = 0\.33 in Jana, 0\.24", said
    ), "the note gives both values of f'"


@pytest.mark.parametrize(
    'atom',
    [
        '\natweight 28.086 atradius 3\nf\' -5 f" 3',
        ' atradius 1.17 f\' -5 f" 3 color 254003000',
        '\nf" 8',
    ],
)
def test_other_values_of_a_jana_atom_type_are_refused(tmp_path, capfd, atom) -> None:
    with pytest.raises(
        edi.IoError, match=r"one\.m50:\d+: the job gives f' and f''.*for Si f' = .* in Jana"
    ):
        _jana(tmp_path, capfd, atom)


def test_an_unknown_setting_of_a_jana_atom_type_is_named(tmp_path, capfd) -> None:
    assert 'atom Si ffra -5' in _jana(tmp_path, capfd, ' atradius 1.17 ffra -5'), (
        'a setting that is not read is named'
    )
