"""Fit admissibility follows only enabled participants of the requested problem."""

import json
import re
import shutil
from itertools import product
from pathlib import Path

import edi as engine
import numpy as np
import pytest

from tests.fixtures.multiphase import participants as case
from tests.fixtures.multiphase import support
from tools.checks.cli_projects import hold_wavelength


def _cubic_s400_seed(cell_length):
    # ADR-0149 §11 projects the cubic metric invariant onto the one free quartic.
    # A 100 ppm fractional width gives a full metric width of 2e-4 (h²+k²+l²)/a².
    hkl = np.array(list(product(range(-2, 3), repeat=3)))
    quartic = (hkl**4).sum(axis=1)
    metric = (hkl**2).sum(axis=1) ** 2 * ((2e-4) ** 2 / cell_length**4)
    return (quartic @ metric) / (quartic @ quartic)


@pytest.mark.parametrize('entry', ['single', 'joint'])
def test_phase_fit_seeds_zero_stephens_and_warns_about_missing_high_angles(tmp_path, capfd, entry):
    edges = {'p': [('alpha', True), ('beta', True)]}
    if entry == 'joint':
        edges['q'] = [('beta', True)]
    root = case.write(
        tmp_path / 'project',
        edges,
        fixed_wavelengths=tuple(edges),
        mode='joint' if entry == 'joint' else None,
    )
    for bank in sorted((root / 'experiments').glob('*.edi')):
        bank.write_text(bank.read_text().replace('1.125()', '1.125'))
    bank = root / 'experiments/00-p.edi'
    bank.write_text(
        bank.read_text()
        + """
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.strain_mixing
_microstructure.size_lorentz
alpha isotropic stephens 0.5 0.02()

loop_
_microstructure_strain_coefficient.structure_id
_microstructure_strain_coefficient.basis_label
_microstructure_strain_coefficient.value
alpha S400 0()
alpha S220 0
"""
    )
    model = engine.Project.load(root)
    target = model.experiments['p']
    terms = {
        row.basis_label: (row.value.value, row.value.free)
        for row in target.microstructure_strain_coefficients
    }
    assert terms == {'S400': (0.0, True), 'S220': (0.0, False)}, (
        'The phase-fit witness must load an all-zero set with only S400 free'
    )
    assert target.microstructure[0].strain_mixing.value == 0.5, (
        'The phase-fit witness must retain positive Lorentzian strain mixing'
    )
    assert max(target.data.axis()) < 90, 'The size witness must exclude the high-angle region'

    previous_level = engine.log_level()
    engine.set_log_level('info')
    capfd.readouterr()
    preambles = []
    fit = model.fit_joint if entry == 'joint' else model.fit
    try:
        fit(on_start=preambles.append)
    finally:
        engine.set_log_level(previous_level)
    log = capfd.readouterr().err
    assert len(preambles) == 1 and np.isfinite(preambles[0].pre_fit.reduced_chi_square), (
        'The phase residual must evaluate its seeded starting point before solving'
    )
    seeds = re.findall(
        r"crysta\.fit\.zero_start: free parameter 'alpha microstructure_strain_coefficient\.S400'"
        r' starts at ([0-9.eE+-]+) instead of 0',
        log,
    )
    assert [float(seed) for seed in seeds] == pytest.approx(
        [_cubic_s400_seed(2.2)], rel=5e-6, abs=0
    ), 'The fit must report the declared Stephens seed once for the participating phase'
    advisory = "crysta.fit.size_without_high_angle: experiment 'p', phase 'alpha'"
    assert log.count(advisory) == 1 and 'above 2theta 90 deg' in log, (
        'The fit must warn once that the free size has no high-angle reflection to constrain it'
    )


@pytest.mark.parametrize('key', case.GRAPHS)
@pytest.mark.parametrize('reverse', [False, True], ids=['forward', 'reverse'])
@pytest.mark.parametrize('entry', ['joint', 'analysis'])
def test_each_active_component_needs_its_own_anchor(tmp_path, key, reverse, entry):
    project = engine.Project.load(str(case.graph(tmp_path / 'input', key, reverse=reverse)))
    if not case.GRAPHS[key][3]:
        with pytest.raises(ValueError, match=r'dilation|null direction'):
            project.fit_joint(
                should_cancel=lambda: True
            ) if entry == 'joint' else project.analysis.fit(should_cancel=lambda: True)
    else:
        result = (
            project.fit_joint(should_cancel=lambda: True)
            if entry == 'joint'
            else project.analysis.fit(should_cancel=lambda: True)
        )
        assert result is not None, 'Every independently anchored active component must be admitted'


@pytest.mark.parametrize(
    'key', ['foreign-wavelength', 'foreign-cell', 'inactive-fixed-bank', 'connected-unanchored']
)
def test_fit_identifiability_is_not_a_load_calculate_or_save_precondition(tmp_path, key):
    project = engine.Project.load(str(case.graph(tmp_path / 'input', key)))
    project.analysis.calculate()
    before = [np.asarray(bank.data.intensity_calc).copy() for bank in project.experiments]
    assert all(np.isfinite(values).all() for values in before), (
        'A singular fit graph must remain calculable'
    )
    project.save_as(str(tmp_path / 'saved'))
    carried = engine.Project.load(str(tmp_path / 'saved'))
    carried.analysis.calculate()
    for values, bank in zip(before, carried.experiments, strict=True):
        np.testing.assert_array_equal(
            np.asarray(bank.data.intensity_calc),
            values,
            err_msg='Saving a calculable model must preserve it when fitting would be singular',
        )


def test_warm_disabled_bridge_removes_its_anchor_and_reenabling_restores_it(tmp_path):
    project = engine.Project.load(str(case.graph(tmp_path / 'input', 'connected-wavelength')))
    project.fit_joint(should_cancel=lambda: True)
    support.enable(support.links(project.experiments['q'])['alpha'], value=False)
    with pytest.raises(ValueError, match=r'dilation|null direction'):
        project.fit_joint(should_cancel=lambda: True)
    support.enable(support.links(project.experiments['q'])['alpha'], value=True)
    project.fit_joint(should_cancel=lambda: True)


@pytest.mark.parametrize('entry', ['single', 'analysis-single', 'joint', 'analysis-joint'])
@pytest.mark.parametrize(
    'selection', ['other-bank-empty', 'disabled-empty', 'unused-empty-first', 'selected-empty']
)
@pytest.mark.parametrize('reverse', [False, True], ids=['forward', 'reverse'])
def test_atom_site_requirement_matches_the_requested_banks(tmp_path, entry, selection, reverse):
    single = 'single' in entry
    edges = {'p': [('alpha', True)], 'q': [('beta', True)]}
    empty = {'beta'}
    if selection == 'disabled-empty':
        edges['q'] = [('alpha', True), ('beta', False)]
    elif selection == 'unused-empty-first':
        edges = {'p': [('beta', True)], 'q': [('beta', True)]}
        empty = {'alpha'}
    elif selection == 'selected-empty':
        empty = {'alpha'}
    project = engine.Project.load(
        str(
            case.write(
                tmp_path / 'input',
                edges,
                fixed_wavelengths=('p', 'q'),
                reverse=reverse,
                mode='single' if single else 'joint',
            )
        )
    )
    for name in empty:
        project.structures[name].atom_sites.clear()
    # An undeclared one-call single fit of a multi-bank project is also a public path.
    # The analysis facade takes the declared single/joint path on the same project.
    should_refuse = (selection == 'selected-empty' and (not single or not reverse)) or (
        selection == 'other-bank-empty' and (not single or reverse)
    )
    call = (
        project.analysis.fit
        if entry.startswith('analysis')
        else project.fit
        if single
        else project.fit_joint
    )
    if should_refuse:
        with pytest.raises(ValueError, match='no atom sites'):
            call(should_cancel=lambda: True)
    else:
        result = call(should_cancel=lambda: True)
        assert result is not None, (
            'Empty structures outside the requested enabled participants must not prevent fitting'
        )


@pytest.mark.parametrize('entry', ['single', 'joint', 'analysis-single', 'analysis-joint'])
@pytest.mark.parametrize('spelling', ['empty-structure-name', 'empty-link-id'])
def test_canonical_phase_identity_cannot_bypass_active_atom_site_requirement(
    tmp_path, entry, spelling
):
    root = case.write(
        tmp_path / 'input',
        {'p': [('alpha', True), ('beta', True)], 'q': [('beta', True)]},
        fixed_wavelengths=('p', 'q'),
        mode='single' if 'single' in entry else 'joint',
    )
    path = root / 'structures/alpha.edi'
    path.write_text(path.read_text().replace('data_alpha', 'data_structure'))
    for path in (root / 'experiments').glob('*.edi'):
        path.write_text(path.read_text().replace('alpha 1.125()', 'structure 1.125()'))
    project = engine.Project.load(str(root))
    project.structures['structure'].atom_sites.clear()
    if spelling == 'empty-structure-name':
        project.structures['structure'].name = ''
    else:
        support.links(project.experiments['p'])['structure'].structure_id = ''
    call = (
        project.analysis.fit
        if entry.startswith('analysis')
        else project.fit
        if entry == 'single'
        else project.fit_joint
    )
    # A joint fit names the empty structure. One experiment's fit meets the taken-away name first:
    # the link then names no structure, or its row falls together with the other phase's.
    refusal = 'no atom sites'
    if 'single' in entry:
        refusal = {
            'empty-structure-name': "'structure' names no structure of the project",
            'empty-link-id': "two fit-state rows named 'p.beta.scale'",
        }[spelling]
    with pytest.raises(ValueError, match=refusal):
        call(should_cancel=lambda: True)


def test_singleton_unnamed_link_compatibility_still_validates_its_atoms(tmp_path):
    root = case.write(
        tmp_path / 'input',
        {'p': [('alpha', True)]},
        fixed_wavelengths={'p'},
        mode='single',
    )
    (root / 'structures/beta.edi').unlink()
    project = engine.Project.load(str(root))
    project.structures['alpha'].atom_sites.clear()
    support.links(project.experiments['p'])['alpha'].structure_id = ''
    with pytest.raises(ValueError, match='no atom sites'):
        project.fit(should_cancel=lambda: True)


def test_joint_fit_uses_mixed_beam_modes_and_radiation_probes(tmp_path):
    # ADR-0041 permits the mixed native axes in this legacy admission witness.
    mixed_modes = engine.Project.load(case.mixed(tmp_path / 'mixed-modes'))
    receipts = []
    admitted = mixed_modes.analysis.fit(should_cancel=lambda: True, on_start=receipts.append)
    assert len(receipts) == 1 and {bank.name for bank in admitted.banks} == {'p', 'q'}, (
        'The constant-wavelength and time-of-flight datasets must both reach a joint fit'
    )

    case_dir = Path(__file__).resolve().parents[3] / 'docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab'
    # The example frees the neutron wavelength; FullProf's fit holds it at 1.91 Å.
    copy = shutil.copytree(case_dir / 'project', tmp_path / 'project')
    assert hold_wavelength(copy) == 1, 'The example frees exactly the neutron wavelength'
    result = engine.Project.load(copy).analysis.fit()
    assert result.converged and {bank.name for bank in result.banks} == {'d1a', 'lab'}, (
        'The published joint PbSO4 fit must converge with both the D1A neutron and lab X-ray banks'
    )
    assert all(bank.n_points > 0 for bank in result.banks), (
        'Both measured beam families must contribute points to the joint result'
    )
    held = json.loads((case_dir / 'expected.json').read_text())['variants']['wavelength-held']
    reference = held['quantities']['rwp']
    assert reference['kind'] == 'reference', 'The compared residual comes from FullProf'
    assert result.rwp == pytest.approx(reference['value'], rel=reference['tol_rel'], abs=0), (
        'The combined fit must agree with the published FullProf weighted residual'
    )
