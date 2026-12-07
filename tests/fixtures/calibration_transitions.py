# SPDX-License-Identifier: BSD-3-Clause
"""Authored inputs and persistence checks for calibrated experiment edits."""

from __future__ import annotations

import re
import subprocess
from dataclasses import dataclass
from importlib.util import find_spec
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks

SOURCE_NAMES = (
    'irf-cw-preserves-receiver-shifts',
    'gsas.prm-bank-1',
    'instprm-bank-2',
    'maud.par-bank-2',
    'cif-cw-displacement',
)
SOURCES = tuple(next(case for case in banks.CASES if case.name == name) for name in SOURCE_NAMES)
OBS = np.array([[63, 23, 3], [64, 29, 4], [65, 19, 2], [66, 31, 5], [67, 17, 3]])
STANDARD = np.array([[58, 70, 5], [59, 72, 6], [60, 68, 4], [61, 71, 5], [62, 69, 3]])
RELATION_ERROR = (
    r'(?i)alias|constraint|relation|shared|calib_v|calib_w|broad_gauss_[vw]|broad_gauss_sigma_[12]'
)
V = '_peak.broad_gauss_v'
U = '_peak.broad_gauss_u'
FULLPROF_XRAY = {
    '_scattering_source.xray_form_factor': 'it1992',
    '_scattering_source.xray_dispersion': 'sasaki1989',
}
THERMAL = '_instrument.calib_d_to_tof_thermal_offset'


@dataclass(frozen=True)
class NativeInput:
    experiment: Path
    fields: dict
    locked: bool


def native_block(folder, name):
    return gemmi.cif.read_file(str(folder / 'experiments' / f'{name}.edi')).sole_block()


def native_data(rows):
    return edi.PdCwlData(
        two_theta=rows[:, 0], intensity_meas=rows[:, 1], intensity_meas_su=rows[:, 2]
    )


def calibration_fields():
    return native.CW_LAW | {
        native.WAVELENGTH: 1.07,
        native.SECOND: 0,
        native.RATIO: 0,
        native.CW_ZERO: -0.18,
        '_instrument.setup_polarization_coefficient': 0,
        V: 0.003,
        native.WIDTH: 0.007,
    }


def receiver(fields, name='experiment1', *, tof=False, shared=False, locked=False):
    project = native.make_project(native.cif_text(fields | native.sample_terms(tof), {}), tof=tof)
    bank = project.experiment
    bank.name = name
    if not tof:
        bank.data = native_data(STANDARD)
    if shared:
        peer = edi.ExperimentFactory.from_cif_str(native.cif_text(fields, {}))
        peer.name = 'peer'
        peer.data = native_data(STANDARD)
        peer.linked_structures.create(structure_id='phase', scale=1)
        project.experiments.add(peer)
        project.fitting_mode = 'joint'
        bank.peak.broad_gauss_u.shared = True
    if tof:
        left, right = bank.peak.broad_gauss_sigma_1, bank.peak.broad_gauss_sigma_2
        delta = fields['_peak.broad_gauss_sigma_2'] - fields['_peak.broad_gauss_sigma_1']
    else:
        left, right = bank.peak.broad_gauss_v, bank.peak.broad_gauss_w
        delta = banks.numeric(fields[native.WIDTH]) - banks.numeric(fields[V])
    project._aliases.create(id='calib_v', param=left)
    project._aliases.create(id='calib_w', param=right)
    project._constraints.create(expression=f'calib_w = calib_v + {delta:.8f}')
    left.free = True
    bank.instrument_locked = locked
    return project


def stage_native(root, *, locked, data_kind='linked', shared=False):
    fields = calibration_fields()
    standard = receiver(fields | FULLPROF_XRAY, shared=shared, locked=locked)
    folder = root / 'standard'
    standard.save_as(folder)
    experiment = folder / 'experiments' / 'experiment1.edi'
    if data_kind != 'embedded':
        text = experiment.read_text()
        text = re.sub(r'(?ms)^loop_\n(?=_data\.).*?(?=^loop_\n|^_[^ \n]+ |\Z)', '', text)
        if data_kind == 'grid':
            text += (
                '\n_data_range.two_theta_min 58\n_data_range.two_theta_max 62\n'
                '_data_range.two_theta_step 1\n'
            )
        else:
            link = root / 'standard.xye'
            np.savetxt(link, STANDARD, fmt='%g')
            text += f"\n_data_source.path '{link.as_posix()}'\n"
        experiment.write_text(text)
    np.savetxt(root / 'sample.xye', OBS, fmt='%g')
    return NativeInput(experiment, fields, locked)


def stage_pcr(root):
    source = banks.FULLPROF / 'cw-1'
    text = (source / 'case.pcr').read_text()
    text = re.sub(r'(?m)^\s*0\s+(!Number of .* parameters)$', r' 1 \1', text)
    lines = text.splitlines()
    index = next(i for i, line in enumerate(lines) if line.startswith('!       U '))
    values = lines[index + 1].split()
    values[1:3] = ['0.003', '0.007']
    lines[index + 1 : index + 3] = [' '.join(values), '0 11 11 0 0 0 0 0']
    (root / 'lab6.irf').write_bytes((source / 'lab6.irf').read_bytes())
    pcr = root / 'standard.pcr'
    np.savetxt(root / 'case.dat', STANDARD, fmt='%g')
    pcr.write_text('\n'.join(lines) + '\n')
    return pcr


def stage_foreign(root, case, *, locked):
    path = banks.source_path(root, case)
    path.write_text(case.text)
    fields = banks.receiver_fields(case)
    prepared = receiver(fields, tof=case.tof, shared=not case.tof, locked=locked)
    prepared.save_as(root / 'before')
    return path, fields


def cli(*args):
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin, (
        'The workflow requires the native extension.'
    )
    binary = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    if not binary.is_file():
        binary = binary.with_suffix('.exe')
    return subprocess.run([binary, *args], capture_output=True, text=True, timeout=15, check=False)


def assert_aliases(project, *, name=None, required=False):
    aliases = {alias.id: alias for alias in project._aliases}
    for alias in aliases.values():
        assert alias.param is not None, (
            f'Relation endpoint {alias.parameter_unique_name} must resolve.'
        )
        if name is not None and alias.id in {'calib_v', 'calib_w'}:
            assert alias.parameter_unique_name.startswith(name + '.'), (
                f'Calibration must name the current experiment {name}.'
            )
    if required:
        assert {'calib_v', 'calib_w'} <= aliases.keys(), (
            'Both authored calibration aliases must survive.'
        )
        assert len(project._constraints) == 1, (
            'The authored local calibration relation must survive.'
        )
    for relation in project._constraints:
        assert relation.lhs_alias in aliases, 'The dependent endpoint must have a declared alias.'
        for endpoint in re.findall(r'[A-Za-z_]\w*', relation.rhs_expr):
            assert endpoint in aliases, f'The independent endpoint {endpoint} must have an alias.'


def assert_values(block, fields):
    defaults = {
        native.KIND: 'law',
        native.LAW: 'polynomial',
        '_peak.gauss_law': 'tan',
        '_peak.lorentz_law': 'tan',
    }
    for tag, value in fields.items():
        actual = banks.token(block, tag)
        wanted = banks.numeric(value)
        if wanted is not None:
            assert banks.numeric(actual or 0) == pytest.approx(wanted, abs=1e-8, rel=5e-6), (
                f'{tag} must retain its authored calibration value, got {actual!r}.'
            )
        else:
            assert (actual or defaults.get(tag)) == str(value).strip("'"), (
                f'{tag} must retain its authored calibration law, got {actual!r}.'
            )


def assert_measured(bank, rows):
    data = bank.data
    np.testing.assert_allclose(
        data.two_theta, rows[:, 0], err_msg='Use the current measurement axis.'
    )
    np.testing.assert_allclose(data.intensity_meas, rows[:, 1], err_msg='Retain measured counts.')
    np.testing.assert_allclose(
        data.intensity_meas_su, rows[:, 2], err_msg='Retain observed errors.'
    )


def assert_native(folder, fields, *, name, locked, rows=None, link=None, relation=True):
    reopened = edi.Project.load(folder)
    bank = reopened.experiments[name]
    block = native_block(folder, name)
    assert block.name == name, (
        'The measurement and experiment block must have the current identity.'
    )
    assert bank.instrument_locked == locked, 'A saved transition must retain its lock state.'
    assert_values(block, fields)
    assert_aliases(reopened, name=name, required=relation)
    if relation and V in fields and native.WIDTH in fields:
        link_expression = next(iter(reopened._constraints)).expression
        match = re.fullmatch(r'calib_w\s*=\s*calib_v\s*\+\s*(\S+)', link_expression)
        assert match is not None, 'The same authored calibration direction must be retained.'
        delta = banks.numeric(fields[native.WIDTH]) - banks.numeric(fields[V])
        assert float(match[1]) == pytest.approx(delta), 'The calibration link keeps its offset.'

    if rows is not None:
        assert_measured(bank, rows)
        assert not block.find_value('_data_range.two_theta_min'), (
            'Observations must not become a grid.'
        )
        source = banks.token(block, '_data_source.path')
        if link is not None:
            assert Path(source or banks.token(block, '_data_source.file_name')).name == link, (
                'The persisted link must name the new measurement file.'
            )
        else:
            assert not source, 'Embedded observations must clear any previous measured-data path.'
    return reopened


def transfer(project, experiment):
    project.experiments.add_from_edi_path(experiment)
    return project.experiments['experiment1']


def destination():
    project = edi.Project(name='sample')
    project.structures.add_from_cif_str(native.PHASE)
    return project


def assert_shared(project, name):
    for bank_name in (name, 'peer'):
        assert project.experiments[bank_name].peak.broad_gauss_u.shared, (
            f'Shared membership for {bank_name} must survive the transition.'
        )
