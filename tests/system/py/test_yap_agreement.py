"""Agreement with the unchanged owner-supplied YAP FullProf model."""

from pathlib import Path

import edi
import pytest

from tests.fixtures.multiphase import fullprof
from tests.fixtures.multiphase.support import stage_delivered_corpus_project
from tests.fixtures.project_save.reference import declared_rule
from tests.fixtures.saved_spelling.reference import saved_pair

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_yap-spodi_3k/project'


def test_delivered_yap_project_has_both_phases_and_physical_occupancies():
    assert PROJECT.is_dir(), 'The first multiphase CLI project must be delivered'
    p = edi.Project.load(PROJECT)
    assert set(p.structures.keys()) == set(fullprof.SITES), (
        'The delivered YAP project must carry both named FullProf phases'
    )
    for name in fullprof.SITES:
        assert all(
            site.occupancy.value == pytest.approx(1, abs=1.1e-5)
            for site in p.structures[name].atom_sites
        ), (
            'Each delivered phase must carry physical site occupancies, '
            'never FullProf normalized occupancies'
        )
    al1 = next(site for site in p.structures['Al2O3'].atom_sites if site.id == 'Al1')
    assert al1.adp_iso.value < 0, 'The admitted negative Al1 Biso must not be silently clamped'


def test_yap_fit_agrees_with_every_other_fullprof_parameter_and_rwp(tmp_path):
    assert PROJECT.is_dir(), 'The independent YAP agreement gate needs the delivered CLI project'
    target = stage_delivered_corpus_project(PROJECT, 'yap-spodi-3k', tmp_path / 'project')
    p = edi.Project.load(target)
    assert len(p.free_parameters) == 56, 'The full YAP fit must retain 56 declared free parameters'
    result = p.fit()
    assert abs(result.rwp / fullprof.reference()['rwp'] - 1) <= 0.05, (
        'The full YAP model Rwp must agree within five percent relative to FullProf 4.08 percent'
    )
    full_actual = fullprof.actual_values(p)
    original_pairs = fullprof.actual_values(p, with_uncertainties=True)
    rule = declared_rule(target)
    expected_saved = {
        key: saved_pair(value, su, rule)[0] for key, (value, su) in original_pairs.items()
    }
    assert set(expected_saved) == set(full_actual), (
        'Written precision covers every original fitted phase parameter'
    )
    saved = tmp_path / 'saved'
    p.save_as(saved)
    reopened = edi.Project.load(saved)
    assert fullprof.actual_values(reopened) == pytest.approx(expected_saved, rel=0, abs=0), (
        'Both fitted phase models roundtrip at the independently derived IUCr written precision'
    )
    p = edi.Project.load(target)
    for name in ('asym_bb_a0', 'asym_bb_b0', 'asym_bb_a1', 'asym_bb_b1'):
        parameter = getattr(p.experiments[0].instrument_profile, name)
        parameter.value = 0
        parameter.free = False
    assert len(p.free_parameters) == 52, (
        'Fixing the four asymmetry coefficients must leave exactly 52 independent fitted values'
    )
    p.fit()
    actual = fullprof.actual_values(p, asymmetry_off=True)
    reference = fullprof.reference(asymmetry_off=True)
    assert len(actual) == len(reference['parameters']) == 52, (
        'The asymmetry-off comparison must cover every independent free value'
    )
    for key, (value, su) in reference['parameters'].items():
        assert abs(actual[key] - value) <= su, (
            'Every asymmetry-off fitted value must agree within its own FullProf uncertainty: '
            + key
        )


def test_verification_page_executes_the_owner_reference_comparison():
    page = ROOT / 'docs/dev/verification/pd-neut-cwl_YAP_multiphase.py'
    assert page.is_file(), 'YAP needs its own executable verification artifact'
    text = page.read_text()
    assert all(
        word in text.lower()
        for word in ('fullprof', 'owner-supplied', 'asymmetry', 'fallback', 'inexact')
    ), 'The page must name the external origin and the inexact-asymmetry fallback rule'
    assert 'pytest.skip' not in text and 'pytest.xfail' not in text, (
        'The independent agreement page must execute its comparisons'
    )


def test_yap_project_reproduces_the_external_instrument_and_profile_settings():
    assert PROJECT.is_dir(), 'YAP settings require the delivered owner-reference project'
    project = edi.Project.load(PROJECT)
    experiment = project.experiments[0]
    assert experiment.instrument_profile.asym_bb_limit.value == 160, (
        'The YAP model must retain the FullProf asymmetry limit in degrees'
    )
    assert experiment.absorption.mu_r.value == pytest.approx(0.0221, abs=0, rel=0), (
        'The YAP model must reproduce the nonzero FullProf absorption setting'
    )
    assert len(experiment.background) == 25, (
        'The YAP model must retain every external interpolated background point'
    )
    assert len(experiment.excluded_regions) == 2, (
        'The YAP model must retain both external excluded regions'
    )
