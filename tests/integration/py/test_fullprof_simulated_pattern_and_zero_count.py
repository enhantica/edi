# SPDX-License-Identifier: BSD-3-Clause
"""FullProf files with a simulated pattern, and files that fit nothing.

The expected values are those of the source files: the 4801 counts of 100 written here, the
simulation's range in its own project file, and the WAVE line of the resolution file.
"""

import shutil
from pathlib import Path

import edi
import pytest

_ROOT = Path(__file__).resolve().parents[3]
_CASE = _ROOT / 'tests/fixtures/instrument_resolution/fullprof/cw-1'
_SIMULATION = _ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
_MEASURED = _ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
_POINTS = 4801  # 24 to 120 degrees in steps of 0.02
_CODES = {'zero': 1, 'displacement': 3, 'transparency': 5, 'wavelength': 7}


def _case(folder: Path, *, codes: dict[str, str] | None = None) -> Path:
    """The CeO2 case with a flat pattern, and with ``codes`` in its calibration line."""
    shutil.copytree(_CASE, folder)
    # FullProf takes no point from the first six lines of an Ins=10 file (fp2k 8.50).
    rows = '! x y sigma\n' * 6 + ''.join(
        f'{24 + 0.02 * i:.2f} 100.0 10.0\n' for i in range(_POINTS)
    )
    (folder / 'case.dat').write_text(rows, encoding='utf-8')
    pcr = folder / 'case.pcr'
    lines = pcr.read_text(encoding='utf-8').splitlines()
    at = next(i for i, line in enumerate(lines) if line.startswith('!  Zero    Code')) + 1
    cells = lines[at].split()
    for name, code in (codes or {}).items():
        cells[_CODES[name]] = code
    lines[at] = ' '.join(cells)
    pcr.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return pcr


def _exported(tmp_path: Path, measured: Path) -> Path:
    """The project folder ``measured`` with a simulated pattern before its own, for FullProf."""
    text = (_SIMULATION / 'experiments/hrpt.edi').read_text(encoding='utf-8')
    simulated = measured / 'experiments/a_simulated.edi'
    simulated.write_text(text.replace('data_hrpt', 'data_a_simulated', 1), encoding='utf-8')
    shutil.copy(_SIMULATION / 'structures/lbco.edi', measured / 'structures/lbco.edi')
    both = edi.Project.load(str(measured))
    assert next(iter(both.experiments.names)) == 'a_simulated', (
        'the project holds the simulated pattern before the measured one'
    )
    both.export('fullprof', str(tmp_path / 'fullprof'))
    return tmp_path / 'fullprof/project.pcr'


def _names(pcr: Path) -> list[str]:
    lines = pcr.read_text(encoding='utf-8').splitlines()
    at = next(i for i, line in enumerate(lines) if line.startswith('!File names of data')) + 1
    end = next(i for i in range(at, len(lines)) if lines[i].startswith('!'))
    return lines[at:end]


def test_a_simulated_pattern_without_a_data_name_is_read_back(tmp_path):
    edi.Project.load(str(_case(tmp_path / 'case'))).save_as(str(tmp_path / 'project'))
    pcr = _exported(tmp_path, tmp_path / 'project')
    assert _names(pcr) == ['pattern_2.dat'], 'only the measured pattern has a data file'
    simulated, measured = edi.Project.load(str(pcr)).experiments
    assert len(simulated.data.intensity_meas) == 0, 'the simulated pattern has no measured points'
    assert list(measured.data.intensity_meas) == [100.0] * _POINTS, (
        'the measured pattern keeps the counts of its own file'
    )


def test_a_simulated_pattern_with_a_data_name_is_still_read(tmp_path):
    shutil.copytree(_MEASURED, tmp_path / 'project')
    pcr = _exported(tmp_path, tmp_path / 'project')
    assert _names(pcr) == ['pattern_1.dat', 'pattern_2.dat'], 'both patterns are named'
    simulated, measured = edi.Project.load(str(pcr)).experiments
    assert len(simulated.data.intensity_meas) == 0, 'the simulated pattern has no measured points'
    assert len(measured.data.intensity_meas) > 0, 'the measured pattern keeps its points'


@pytest.mark.parametrize('name', list(_CODES))
def test_a_code_counts_for_nothing_when_no_parameter_is_fitted(tmp_path, name):
    project = edi.Project.load(str(_case(tmp_path / 'case', codes={name: '11.0'})))
    instrument = project.experiments[0].instrument
    assert instrument.setup_wavelength.value == 1.54056, (
        'the wavelength is that of the resolution file'
    )
    assert instrument.setup_wavelength.free is False, (
        'a file that fits nothing leaves the wavelength fixed'
    )
    assert instrument.calib_twotheta_offset.value == 0.02028, 'the zero shift is that of the file'
    assert instrument.calib_twotheta_offset.free is False, (
        'a file that fits nothing leaves the zero shift fixed'
    )


def test_a_fitted_wavelength_of_the_resolution_file_is_still_refused(tmp_path):
    pcr = _case(tmp_path / 'case', codes={'wavelength': '11.0'})
    text = pcr.read_text(encoding='utf-8')
    counted = text.replace(' 0    !Number of refined', ' 1    !Number of refined')
    assert counted != text, 'the case holds the count of fitted parameters'
    pcr.write_text(counted, encoding='utf-8')
    with pytest.raises(edi.IoError, match=r'which the resolution file .* supplies'):
        edi.Project.load(str(pcr))
