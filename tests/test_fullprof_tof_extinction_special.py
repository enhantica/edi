# SPDX-License-Identifier: BSD-3-Clause
"""FullProf's TOF extinction and special reflections open with the WISH Ho2BaCuO5 example.

Every expected value is read from the control file's own text: each pattern's Extinc of the
magnetic phase, and its special-reflection rows with their codes. FullProf pairs rows such as
(1 2 1) and (1 -2 -1) under one code; in the magnetic group's Laue class 2/m they are two orbits,
so both are kept and the shared code ties them. Only a code used once is checked as free.
"""

import shutil
from pathlib import Path

import edi
import pytest

_SOURCE = (
    Path(__file__).resolve().parent / 'fixtures' / 'symmetry_mode_fitting' / 'wish' / 'source'
)
_MAIN = 'Ho2BaCuO5'


def _pcr_blocks() -> list[dict]:
    """Per pattern of phase 1: Extinc with its code, and the special rows as written."""
    lines = (_SOURCE / 'Ho2BaCuO5_1p5K_modes.pcr').read_text(encoding='utf-8').splitlines()
    blocks = []
    for i, line in enumerate(lines):
        if line.startswith(
            '!-------> Profile Parameters for Pattern #'
        ) and line.rstrip().endswith('Phase #   1'):
            values = lines[i + 2].split()
            codes = lines[i + 3].split()
            rows = []
            j = (
                next(
                    k for k in range(i, len(lines)) if lines[k].startswith('! Special reflections')
                )
                + 2
            )
            while j < len(lines) and not lines[j].startswith('!'):
                rows.append([float(field) for field in lines[j].split()])
                j += 1
            blocks.append({
                'extinc': float(values[1]),
                'code': float(codes[1]),
                'rows': rows,
            })
    return blocks


def _single_use(blocks: list[dict]) -> set[int]:
    numbers = [int(abs(block['code']) // 10) for block in blocks]
    numbers += [
        int(abs(row[k]) // 10) for block in blocks for row in block['rows'] for k in (5, 7, 9)
    ]
    return {number for number in numbers if number and numbers.count(number) == 1}


@pytest.fixture(scope='module')
def project(tmp_path_factory):
    folder = tmp_path_factory.mktemp('wish')
    for item in _SOURCE.iterdir():
        shutil.copyfile(item, folder / item.name)
    return edi.Project.load(str(folder / 'Ho2BaCuO5_1p5K_modes.pcr'))


def test_each_bank_carries_its_extinction(project):
    blocks = _pcr_blocks()
    single = _single_use(blocks)
    assert len(project.experiments) == len(blocks) == 4, 'one experiment per FullProf pattern'
    for experiment, block in zip(project.experiments, blocks, strict=True):
        link = experiment.linked_structures[_MAIN]
        assert link.extinction.value == pytest.approx(block['extinc'], rel=1e-12), (
            "the phase keeps its pattern's Extinc"
        )
        if block['code'] == 0 or int(block['code'] // 10) in single:
            assert link.extinction.free == (block['code'] != 0), 'Extinc is free when coded'
        for other in experiment.linked_structures:
            if other.structure_id != _MAIN:
                assert other.extinction.value == 0 and not other.extinction.free, (
                    'the impurity phase has no extinction'
                )


def test_special_reflections_keep_every_row(project):
    blocks = _pcr_blocks()
    single = _single_use(blocks)
    for experiment, block in zip(project.experiments, blocks, strict=True):
        rows = experiment.special_reflections
        written = block['rows']
        assert len(rows) == len(written), 'every special-reflection row is kept'
        for row, source in zip(rows, written, strict=True):
            assert row.structure_id == _MAIN, 'special rows belong to the magnetic phase'
            assert (row.index_h, row.index_k, row.index_l) == tuple(
                int(value) for value in source[:3]
            ), 'special rows keep their indices'
            for parameter, value, code in (
                (row.broad_gauss_sigma_0, source[4], source[5]),
                (row.broad_lorentz_gamma_0, source[6], source[7]),
                (row.calib_d_to_tof_offset, source[8], source[9]),
            ):
                assert parameter.value == pytest.approx(value, rel=1e-12), (
                    'special terms keep their values'
                )
                if code == 0 or int(code // 10) in single:
                    assert parameter.free == (code != 0), 'special terms are free when coded'
