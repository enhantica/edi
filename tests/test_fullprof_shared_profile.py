# SPDX-License-Identifier: BSD-3-Clause
"""Shared profile directions survive FullProf's phase-specific width rows."""

import subprocess
from pathlib import Path

import edi
import pytest

from tools.ci.edi_native import executable

_PROJECTS = Path(__file__).resolve().parents[1] / 'docs' / 'user' / 'cli'
_TOF_TERMS = (
    ('broad_gauss_sigma_2', 'size_gauss'),
    ('broad_gauss_sigma_1', 'strain_gauss'),
    ('broad_lorentz_gamma_2', 'size_lorentz'),
    ('broad_lorentz_gamma_1', 'strain_lorentz'),
)


def _export(project, tmp_path):
    project.save_as(tmp_path / 'native')
    result = subprocess.run(
        [
            str(executable('cli/easydiffraction')),
            'export-fullprof',
            str(tmp_path / 'native'),
            str(tmp_path / 'fullprof'),
        ],
        capture_output=True,
        text=True,
        check=False,
    )
    assert result.returncode == 0, result.stderr
    return Path(result.stdout.strip())


def test_tof_shared_widths_reopen_with_each_phases_own_directions(tmp_path):
    project = edi.Project.load(_PROJECTS / 'pd-neut-tof_lbco-si-mcstas' / 'project')
    experiment = project.experiments[0]
    experiment.peak_profile.function = edi.PeakProfileTypeEnum.TOF_PSEUDO_VOIGT
    for width, _ in _TOF_TERMS:
        parameter = getattr(experiment.instrument_profile, width)
        parameter.value = 0.1
        parameter.free = True
    starts = dict(
        zip((link.structure_id for link in experiment.linked_structures), (0.2, 0.4), strict=True)
    )
    for structure, start in starts.items():
        terms = {term: edi.Parameter(start) for _, term in _TOF_TERMS}
        for parameter in terms.values():
            parameter.free = True
        experiment.microstructure.create(structure_id=structure, **terms)

    control = _export(project, tmp_path)
    reopened = edi.Project.load(control).experiments[0]
    for width, term in _TOF_TERMS:
        instrument = getattr(reopened.instrument_profile, width)
        assert instrument.value == pytest.approx(0.1, abs=1e-15, rel=0)
        assert instrument.free
        for structure, start in starts.items():
            phase = getattr(reopened.microstructure[structure], term)
            assert phase.value == start
            assert phase.free

    _assert_distinct_tof_directions_refused(control)


def _assert_distinct_tof_directions_refused(control):
    lines = control.read_text(encoding='utf-8').splitlines()
    _, follower = [i for i, line in enumerate(lines) if line.startswith('! Sigma-2 ')]
    total, code = (lines[follower + offset].split() for offset in (1, 2))
    for offset, fields, replacement in (
        (1, total, str(float(total[0]) + 0.01)),
        (2, code, '991'),
        (2, code, str(float(code[0]) + 1e-8)),
    ):
        changed = lines.copy()
        changed[follower + offset] = ' '.join([replacement, *fields[1:]])
        control.write_text('\n'.join(changed) + '\n', encoding='utf-8')
        with pytest.raises(edi.IoError, match='vary the same peak coefficient independently'):
            edi.Project.load(control)

    # Equal width rows still need identical multipliers when all phase terms are fixed.
    for prefix, samples in (('! Sigma-2 ', (4, 5)), ('! Gamma-2 ', (3, 4))):
        leader, follower = [i for i, line in enumerate(lines) if line.startswith(prefix)]
        values = lines[leader + 1]
        codes = lines[leader + 2].split()
        for sample in samples:
            codes[sample] = '0'
        lines[leader + 2] = ' '.join(codes)
        if prefix == '! Sigma-2 ':
            codes[0] = str(float(codes[0]) + 1e-8)
        lines[follower + 1] = values
        lines[follower + 2] = ' '.join(codes)
    control.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    with pytest.raises(edi.IoError, match='vary the same peak coefficient independently'):
        edi.Project.load(control)


def test_cw_shared_asymmetry_reopens_after_removing_a_fixed_phase_term(tmp_path):
    project = edi.Project.load(_PROJECTS / 'pd-neut-cwl_yalo3-al2o3-spodi' / 'project')
    profile = project.experiments[0].instrument_profile
    for suffix in ('0', '1'):
        a = getattr(profile, f'asym_bb_a{suffix}')
        b = getattr(profile, f'asym_bb_b{suffix}')
        a.value = 0.1
        a.free = True
        b.value = 0.2
        b.free = False
    control = _export(project, tmp_path)
    lines = control.read_text(encoding='utf-8').splitlines()
    _, follower = [i for i, line in enumerate(lines) if line.startswith('! Pref1 Pref2 Asy1 ')]
    values = lines[follower + 1].split()
    values[2:6] = [str(-0.1 + 3 * 0.4), '-0.4'] * 2
    lines[follower + 1] = ' '.join(values)
    control.write_text('\n'.join(lines) + '\n', encoding='utf-8')

    reopened = edi.Project.load(control).experiments[0].instrument_profile
    for suffix in ('0', '1'):
        a = getattr(reopened, f'asym_bb_a{suffix}')
        assert a.value == pytest.approx(0.1, abs=1e-15, rel=0)
        assert a.free


def _pcr_with_own_widths(tmp_path, *, shared_code):
    """Two phases whose Gaussian widths vary on their own, with no sample codewords."""
    project = edi.Project.load(_PROJECTS / 'pd-neut-tof_lbco-si-mcstas' / 'project')
    experiment = project.experiments[0]
    experiment.peak_profile.function = edi.PeakProfileTypeEnum.TOF_PSEUDO_VOIGT
    experiment.instrument_profile.broad_gauss_sigma_2.value = 0.1
    experiment.instrument_profile.broad_gauss_sigma_2.free = True
    control = _export(project, tmp_path)
    lines = control.read_text(encoding='utf-8').splitlines()
    leader, follower = [i for i, line in enumerate(lines) if line.startswith('! Sigma-2 ')]
    total, codes = (lines[follower + offset].split() for offset in (1, 2))
    total[0], codes[0] = '0.4', '991'
    lines[follower + 1], lines[follower + 2] = ' '.join(total), ' '.join(codes)
    if shared_code:
        # The second phase's width moves with the first phase's Sigma-1.
        first = lines[leader + 2].split()
        first[1] = '991'
        lines[leader + 2] = ' '.join(first)
    control.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return control


def test_a_tof_phase_refines_its_own_width_beside_the_shared_one(tmp_path):
    project = edi.Project.load(_pcr_with_own_widths(tmp_path, shared_code=False))
    experiment = project.experiments[0]
    own = experiment.microstructure[experiment.linked_structures[1].structure_id].size_gauss
    assert experiment.instrument_profile.broad_gauss_sigma_2.value == pytest.approx(0.1)
    assert experiment.instrument_profile.broad_gauss_sigma_2.free
    # FullProf adds the sample term to the shared width: 0.1 + 0.3 is the width of the file.
    assert own.value == pytest.approx(0.3)
    assert own.free


def test_a_tof_width_that_shares_its_codeword_follows_by_a_constraint(tmp_path):
    project = edi.Project.load(_pcr_with_own_widths(tmp_path, shared_code=True))
    experiment = project.experiments[0]
    own = experiment.microstructure[experiment.linked_structures[1].structure_id].size_gauss
    assert own.value == pytest.approx(0.3)
    assert not own.free
    assert experiment.instrument_profile.broad_gauss_sigma_1.free
    assert len(project.analysis.constraints) == 1


@pytest.mark.parametrize('job', [5, 7])
@pytest.mark.parametrize('phase', [0, 5, 7])
def test_a_resolution_file_sets_the_profile_unless_the_phase_names_another(tmp_path, job, phase):
    """Phase Npr 0 and 7 give fp2k 8.50 one pattern for either job Npr; 5 gives another."""
    source = Path(__file__).parent / 'fixtures/instrument_resolution/fullprof/cw-res1-pv-header'
    text = (source / 'case.pcr').read_text(encoding='utf-8')
    for old, new in (
        ('\n0 5 1 0 0 0 1 ', f'\n0 {job} 1 0 0 0 1 '),
        ('25379948.000   0   7   1', f'25379948.000   0   {phase}   1'),
    ):
        assert text.count(old) == 1
        text = text.replace(old, new)
    (tmp_path / 'case.pcr').write_text(text, encoding='utf-8')
    (tmp_path / 'lab6.irf').write_bytes((source / 'lab6.irf').read_bytes())
    data = ''.join(f'{24 + 0.02 * i:.2f} 100 10\n' for i in range(4801))
    (tmp_path / 'case.dat').write_text('XYDATA\nINTER 1 1 0 0\n' + data, encoding='utf-8')
    if phase == 5:
        with pytest.raises(edi.IoError, match='its own peak shape'):
            edi.Project.load(tmp_path / 'case.pcr')
        return
    profile = edi.Project.load(tmp_path / 'case.pcr').experiments[0].peak_profile.function
    assert profile == edi.PeakProfileTypeEnum.CWL_TCH_PSEUDO_VOIGT
