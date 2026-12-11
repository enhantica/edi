# SPDX-License-Identifier: BSD-3-Clause
"""An instrument file that stops using a Shared term is refused (ADR-0129)."""

import edi
import pytest
from fixtures import instrument_cif_source as native


def _project(mode='joint'):
    text = native.cif_text(native.CW_LAW, {})
    project = native.make_project(text, tof=False)
    second = edi.ExperimentFactory.from_cif_str(text.replace('data_bank', 'data_second'))
    project.experiments.add(second)
    second.data = project.experiments['bank'].data
    project.fitting_mode = mode
    return project


def _source(tmp_path, fields, knots):
    path = tmp_path / 'source.cif'
    path.write_text(native.cif_text(fields, knots), encoding='utf-8')
    return str(path)


@pytest.mark.parametrize('name', ['bank', 'second'])
@pytest.mark.parametrize('term', ['broad_gauss_u', 'broad_lorentz_z'])
def test_a_table_does_not_replace_a_shared_law_term(tmp_path, name, term):
    project = _project()
    getattr(project.experiments['bank'].instrument_profile, term).shared = True
    bank = project.experiments[name]
    before = getattr(bank.instrument_profile, term).value
    table = _source(tmp_path, native.CW_TABLE, native.CW_KNOTS)
    with pytest.raises(ValueError, match=rf'Shared .*{term}.*{name}.*nothing was loaded'):
        bank.load_instrument_file(table)
    assert bank.instrument_file is None
    assert getattr(bank.instrument_profile, term).value == before


def test_a_table_loads_when_the_shared_group_has_no_effect(tmp_path):
    project = _project('single')
    project.experiments['bank'].instrument_profile.broad_lorentz_z.shared = True
    bank = project.experiments['second']
    bank.load_instrument_file(_source(tmp_path, native.CW_TABLE, native.CW_KNOTS))
    assert bank.instrument_file == 'source.cif'


@pytest.mark.parametrize('width', [0.028, 0.051])
def test_a_law_loads_over_a_shared_law_term(tmp_path, width):
    project = _project()
    project.experiments['bank'].instrument_profile.broad_gauss_w.shared = True
    bank = project.experiments['second']
    bank.load_instrument_file(_source(tmp_path, native.CW_LAW | {native.WIDTH: width}, {}))
    assert bank.instrument_file == 'source.cif'
    assert bank.instrument_profile.broad_gauss_w.value == width
