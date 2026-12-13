"""MAUD asymmetry import against its original CW broadening law."""

from __future__ import annotations

import math
import re
import shutil
from dataclasses import replace
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.maud_asymmetry import reference

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures' / 'maud_asymmetry'
# Bounds compared with direct FCJ quadrature (see the fixture README).
LOW_ANGLE_RMS_LIMIT = {
    'shared': 0.19,
    'cpd1h': 0.27,
    'y2o3': 0.06,
    'film1': 0.65,
    'default': 0.62,
    'gtial1': 0.001,
    'lcls': 0.001,
}
ACTIVE = ('shared', 'cpd1h', 'y2o3', 'film1', 'default')
NUMERIC_TOKEN = re.compile(r'(?<![A-Za-z])[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?')


def _import(path):
    project = edi.Project(name='maud-profile')
    project.experiments.clear()
    project.structures.clear()
    project.experiments.add(
        edi.ExperimentFactory.from_scratch(
            name='bank',
            beam_mode='constant wavelength',
            radiation_probe='xray',
            peak_type='cwl_tch_pseudo_voigt_fcj',
        )
    )
    bank = project.experiments['bank']
    bank.load_instrument_file(str(path))
    return project, bank


def _isolated_line(project, bank, centre, axis, wavelength):
    # Only (100) is in this window. b and c make their Bragg condition unreachable.
    a = wavelength / (2 * math.sin(math.radians(centre / 2)))
    project.structures.clear()
    project.structures.add_from_cif_str(
        f"""data_isolated
_edi.schema_version 3
_space_group.name_h_m 'P m m m'
_cell.length_a {a:.17g}
_cell.length_b {wavelength / 3:.17g}
_cell.length_c {wavelength / 4:.17g}
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
Si Si a Biso 0 0 0 1 0
"""
    )
    bank.linked_structures.clear()
    bank.linked_structures.create(structure_id='isolated', scale=1)
    bank.data = edi.PdCwlData(
        two_theta=axis, intensity_meas=np.zeros_like(axis), intensity_meas_su=np.ones_like(axis)
    )
    project.calculate()
    return np.asarray(bank.data.intensity_calc)


def _fcj_parameters(bank):
    return tuple(
        getattr(bank.instrument_profile, f'asym_fcj_{slit}', None) for slit in ('sl', 'dl')
    )


def _rms(errors):
    return float(np.sqrt(np.mean(np.square(errors))))


def test_maud_reference_follows_the_discrete_neighbour_boundary():
    instrument = replace(
        reference.read_fixture(FIXTURES / 'default.par'),
        coefficients=(2,),
        exponents=(1,),
        tan_asymmetry=False,
        truncation=0.15,
    )
    axis = 40 + np.arange(6) * 0.1
    impulse = np.array([0.0, 0.0, 0.0, 1.0, 0.0, 0.0])
    expected = math.exp(-2 * 0.2**2) / (1 + math.exp(-2 * 0.1**2) + math.exp(-2 * 0.2**2))
    forward = reference.maud_asymmetry(axis, impulse, instrument)
    reverse = reference.maud_asymmetry(axis[::-1], impulse[::-1], instrument)
    assert forward[1] == pytest.approx(expected) and forward[0] == 0, (
        'The MAUD reference must include the first point beyond the truncation boundary.'
    )
    assert np.array_equal(forward, reverse[::-1]), (
        'Reversing the grid must leave the MAUD tail on the same physical side.'
    )


@pytest.mark.parametrize('example', LOW_ANGLE_RMS_LIMIT)
def test_maud_import_reproduces_the_low_angle_profile(example):
    source = FIXTURES / f'{example}.par'
    instrument = reference.read_fixture(source)
    project, bank = _import(source)
    low, high, symmetric_error = [], [], []
    # The original y2o3 scan and the U13 default both use 0.02 degrees.
    step = 0.02 if example == 'y2o3' else 0.004
    for centre, axis, symmetric, target in reference.isolated_peaks(instrument, step=step):
        profile = _isolated_line(project, bank, centre, axis, instrument.wavelength)
        errors = low if centre < 90 else high
        usable = np.isfinite(profile).all() and profile.max() > 0
        if centre < 90:
            assert usable, 'The low-angle isolated Bragg peak must be finite and nonempty.'
            symmetric_error.append(reference.relative_l2(symmetric, target))
        errors.append(reference.relative_l2(profile, target) if usable else float('nan'))

    low_rms, high_rms = _rms(low), _rms(high)
    print(f'{example}: low-angle RMS {low_rms:.4%}; above 90° RMS {high_rms:.4%}')
    assert low_rms < LOW_ANGLE_RMS_LIMIT[example], (
        f'{example} must reproduce MAUD below 90° within the independent FCJ fit envelope; '
        f'observed RMS {low_rms:.4%}.'
    )
    parameters = _fcj_parameters(bank)
    axial_sum = sum(parameter.value for parameter in parameters if parameter is not None)
    if example in ACTIVE:
        assert axial_sum > 0 and low_rms < _rms(symmetric_error), (
            'Active MAUD asymmetry must map to FCJ and improve on the symmetric profile.'
        )
    else:
        assert axial_sum == 0, 'An off MAUD asymmetry must leave the profile symmetric.'


def _save_note(saved):
    block = gemmi.cif.read_file(str(saved / 'experiments/bank.edi')).sole_block()
    return gemmi.cif.as_string(block.find_value('_instrument_file.note') or '')


@pytest.mark.parametrize('example', ACTIVE)
def test_maud_conversion_note_survives_without_reapplying_conversion(tmp_path, example):
    source = tmp_path / f'{example}.par'
    shutil.copyfile(FIXTURES / source.name, source)
    instrument = reference.read_fixture(source)
    project, bank = _import(source)
    project.structures.add_from_cif_path(FIXTURES.parent / 'instrument_resolution/ceria.cif')
    bank.linked_structures.create(structure_id=project.structures[0].name, scale=1)
    axis = np.linspace(30, 70, 81)
    bank.data = edi.PdCwlData(
        two_theta=axis, intensity_meas=np.zeros_like(axis), intensity_meas_su=np.ones_like(axis)
    )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    note = _save_note(saved)
    reported = [float(token) for token in NUMERIC_TOKEN.findall(note)]
    for coefficient in (*instrument.coefficients, instrument.truncation):
        assert any(
            math.isclose(value, coefficient, rel_tol=5e-5, abs_tol=1e-8) for value in reported
        ), f'MAUD instrument provenance must retain source asymmetry value {coefficient}.'
    assert 'maud' in note.lower() and re.search(r'(?:residual|relative|l2)', note.lower()), (
        'The saved note must identify MAUD and describe the conversion residual.'
    )
    assert re.search(r'\d\s*%', note), (
        'The MAUD conversion note must contain a numeric fit residual.'
    )
    assert re.search(r'\d\s*%\s+above\s+90', note.lower()), (
        'The MAUD conversion note must report the above-90-degree residual separately.'
    )

    source.write_text('The original instrument file is no longer available.\n', encoding='ascii')
    reopened = edi.Project.load(saved)
    restored = reopened.experiments['bank']
    assert all(p is not None and not p.free for p in _fcj_parameters(restored)), (
        'The native experiment must restore the fixed FCJ terms without its foreign source.'
    )
    assert restored.instrument_file == source.name, (
        'Reopening without the MAUD source must preserve its provenance.'
    )
    sentinel = (0.015625, 0.03125)
    for parameter, value in zip(_fcj_parameters(restored), sentinel, strict=True):
        parameter.value = value
    edited = tmp_path / 'edited'
    reopened.save_as(edited)

    edited_project = edi.Project.load(edited)
    restored_again = edited_project.experiments['bank']
    assert tuple(p.value for p in _fcj_parameters(restored_again)) == sentinel, (
        'Reopening edited FCJ values must read the persisted values without rerunning conversion.'
    )
    assert _save_note(edited) == note, (
        'Native edits must retain the original MAUD conversion note as provenance.'
    )


def test_maud_note_reports_residual_of_stored_apertures(tmp_path):
    source = tmp_path / 'residual.par'
    text = (FIXTURES / 'shared.par').read_text()
    # Keep the mixing law within [0,1] and move the truncation off a grid point.
    source.write_text(
        text.replace('0.012', '0.0012').replace('truncation 0.4', 'truncation 0.417')
    )
    instrument = reference.read_fixture(source)
    project, _ = _import(source)
    saved = tmp_path / 'residual'
    project.save_as(saved)
    block = gemmi.cif.read_file(str(saved / 'experiments/bank.edi')).sole_block()
    apertures = tuple(
        float(block.find_value(f'_instrument_profile.asym_fcj_{slit}')) for slit in ('sl', 'dl')
    )
    match = re.search(
        r'residual\s+(\d+(?:\.\d+)?)\s*%,\s*(\d+(?:\.\d+)?)\s*%\s+above\s+90',
        _save_note(saved),
    )
    assert match, 'The note must report the complete and above-90-degree discrepancies.'

    expected = reference.conversion_note_residual(instrument, apertures)
    reported = tuple(map(float, match.groups()))
    print(f'MAUD stored apertures {apertures}: independent RMS {expected}; note {reported}')
    assert reported == pytest.approx(expected, abs=0.06), (
        'The conversion note must agree with the independent MAUD/FCJ RMS for saved apertures.'
    )
