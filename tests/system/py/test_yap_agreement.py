"""Agreement with the unchanged owner-supplied YAP FullProf model."""

import shutil
from pathlib import Path

import edi
import pytest
from edi.verification import restrict_to_included

from tests.fixtures.multiphase import fullprof
from tests.fixtures.multiphase.support import assert_delivered_corpus_projection
from tests.fixtures.project_save.reference import declared_rule
from tests.fixtures.saved_spelling.reference import saved_pair
from tests.fixtures.table_display.metadata_bytes import pre_catalogue_bytes
from tests.fixtures.unmeasured_powder import YAP, retained_yap_experiment, yap_unmeasured_points

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects' / YAP / 'project'
FULLPROF = ROOT / 'knowledge/fitting/fullprof' / YAP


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

    def experiment_bytes(path):
        original = retained_yap_experiment(path.relative_to(ROOT).as_posix(), path.read_bytes())
        return pre_catalogue_bytes(path, source_bytes=original)

    assert_delivered_corpus_projection(PROJECT, 'yap-spodi-3k', experiment_bytes=experiment_bytes)
    target = shutil.copytree(PROJECT, tmp_path / 'project')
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
    asymmetry_control = shutil.copytree(PROJECT, tmp_path / 'asymmetry-control')
    p = edi.Project.load(asymmetry_control)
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
    pcr = (FULLPROF / 'yap_3k.pcr').read_text(encoding='ascii').splitlines()
    exclusions = next(i for i, line in enumerate(pcr) if line.startswith('! Excluded regions'))
    low, high = (tuple(map(float, row.split())) for row in pcr[exclusions + 1 : exclusions + 3])
    unmeasured = yap_unmeasured_points()
    assert list(experiment.excluded_regions) == [high], (
        'The stored YAP region retains the external high-angle limits'
    )
    assert list(experiment.unmeasured_regions) == [(unmeasured[0], unmeasured[-1])], (
        'The low-angle padding is independently recovered from the original observations'
    )
    original = (FULLPROF / 'yap_3k.dat').read_text(encoding='ascii').splitlines()
    measured = [
        x
        for x, _, su in (map(float, row.split()) for row in original)
        if su > 0 and not low[0] <= x <= low[1] and not high[0] <= x <= high[1]
    ]
    assert restrict_to_included(experiment, experiment.data.axis()).tolist() == measured, (
        'The delivered YAP fit selects the same measured angles as the external file and regions'
    )
