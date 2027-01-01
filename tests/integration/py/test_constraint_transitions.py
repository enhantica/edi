"""Declaration edits invalidate results and obey save admission (ADR-0078)."""

import runpy
from pathlib import Path

import edi as engine
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[3]
MATERIALIZE = runpy.run_path(str(ROOT / 'tests/fixtures/constraint_expressions/project.py'))[
    'materialize'
]
ALIASES = [('a', 'phase.atom_site.A.adp_iso'), ('b', 'phase.atom_site.B.adp_iso')]


def test_adapter_python_save_keeps_three_uncertainty_states(tmp_path):
    offset_alias = ('offset', 'bank.instrument.calib_twotheta_offset')
    width_alias = ('width', 'bank.instrument_profile.broad_gauss_w')
    root = MATERIALIZE(
        tmp_path / 'input',
        [*ALIASES, offset_alias, width_alias],
        ['b = 2*a + 1', 'offset = width/10'],
    )
    structure = root / 'structures/phase.edi'
    text = structure.read_text()
    assert '0.7 0.3' in text and '0.3 0.8' in text, (
        'The authored atomic rows expose the independent A and constrained B to the reader'
    )
    structure.write_text(text.replace('0.7 0.3', '0.7 0.3(0)').replace('0.3 0.8', '0.3 1.6(0)'))
    experiment = root / 'experiments/bank.edi'
    measured = experiment.read_text()
    assert '_peak.broad_gauss_w 0.15' in measured, (
        'The measured fixture has the fixed bank width that becomes the explicitly unknown source'
    )
    experiment.write_text(
        measured.replace('_peak.broad_gauss_w 0.15', '_peak.broad_gauss_w 0.3()').replace(
            '_instrument.calib_twotheta_offset 0', '_instrument.calib_twotheta_offset 0.03()'
        )
    )
    analysis = root / 'analysis/analysis.edi'
    with analysis.open('a') as output:
        output.write(
            '\n_fit_result.result_kind deterministic\n_fit_result.success true\n'
            '_fit_result.n_parameters 2\n_fit_result.n_free_parameters 2\n'
            '_fit_result.covariance_available true\nloop_\n'
            '_fit_result_parameter.id\n_fit_result_parameter.value\n_fit_result_parameter.uncertainty\n'
            'phase.atom_site.A.adp_iso 0.3 0\n'
            'bank.instrument_profile.broad_gauss_w 0.3 ?\n'
        )
    project = engine.Project.load(root)

    def assert_states(held):
        zero = held.structure.atom_sites[1].adp_iso
        unknown = held.experiment.instrument.calib_twotheta_offset
        untouched = held.structure.cell.length_b
        assert zero.user_constrained and zero.value == pytest.approx(1.6), (
            'The one-input structure relation really writes 2(0.3)+1 to its target'
        )
        assert unknown.user_constrained and unknown.value == pytest.approx(0.03), (
            'The one-input instrument relation really writes the authored width divided by ten'
        )
        assert (zero.uncertainty_state, zero.uncertainty) == (('known', 0), 0), (
            'The adapter and Python preserve a constrained known-zero uncertainty'
        )
        assert (unknown.uncertainty_state, unknown.uncertainty) == (('unknown', None), None), (
            'The adapter and Python preserve a constrained unknown as a separate state'
        )
        assert (untouched.uncertainty_state, untouched.uncertainty) == (('none', None), None), (
            'The same calculation cannot turn an unfitted independent length into a known zero'
        )

    project.analysis.calculate()
    assert_states(project)
    target = tmp_path / 'saved'
    project.save_as(target)
    assert_states(project)
    reopened = engine.Project.load(target)
    reopened.analysis.calculate()
    assert_states(reopened)
    independent = reopened.structure.cell.length_b
    for state, number in [('known', 0.125), ('known', 0.0), ('none', None)]:
        independent.uncertainty_state = (state, number)
        assert independent.uncertainty_state == (state, number), (
            'The Edi property sets the state and number together'
        )
        assert independent.uncertainty == number, (
            'The legacy numeric property agrees with the typed setter'
        )
        with pytest.raises(ValueError, match='only a fit makes an uncertainty unknown'):
            independent.uncertainty_state = ('unknown', None)
        assert (independent.uncertainty_state, independent.uncertainty) == (
            (state, number),
            number,
        ), 'A refused unknown leaves the state and the number as they were'
    independent.uncertainty = 0.25
    assert independent.uncertainty_state == ('known', 0.25), (
        'The original numerical setter remains usable by existing Edi scripts'
    )
    independent.uncertainty = None
    assert independent.uncertainty_state == ('none', None), (
        'The original setter still clears both components through None'
    )


@pytest.mark.parametrize('category', ['data', 'refln'])
def test_declaration_only_change_renews_held_computed_category(tmp_path, category):
    project = engine.Project.load(MATERIALIZE(tmp_path / 'input', ALIASES, ['b = 2*a + 1']))
    project.analysis.calculate()
    held = project.experiment.data if category == 'data' else project.experiment.refln
    field = 'intensity_calc' if category == 'data' else 'f_squared_calc'
    before = np.asarray(getattr(held, field)).copy()
    target = project.structure.atom_sites[1].adp_iso
    state = (target.value, target.free, target.user_constrained)
    project.analysis.constraints['b'].expression = 'b = 3*a + 1'
    assert (target.value, target.free, target.user_constrained) == state, (
        'the witness must change only the declaration, with no incidental parameter write'
    )
    renewed = np.asarray(getattr(held, field)).copy()
    assert target.value == pytest.approx(1.9, abs=2e-14), (
        'a held category read must apply the new expression at a=0.3'
    )
    assert not np.allclose(renewed, before, equal_nan=True), (
        'the old computed array must not survive a physically different declaration'
    )
    project.analysis.calculate()
    assert np.allclose(renewed, getattr(held, field), equal_nan=True, rtol=1e-12, atol=1e-12), (
        'lazy renewal must equal a subsequent explicit calculation of the same declaration'
    )


@pytest.mark.parametrize('invalid', ['reserved', 'dangling'])
@pytest.mark.parametrize('history', ['alias-only', 'last-removed', 'disabled'])
def test_invalid_alias_save_refuses_before_disk_publication(tmp_path, invalid, history):
    expressions = [] if history == 'alias-only' else ['b = 2*a + 1']
    project = engine.Project.load(MATERIALIZE(tmp_path / 'input', ALIASES, expressions))
    if history == 'last-removed':
        project.analysis.constraints.remove('b')
    elif history == 'disabled':
        project.analysis.constraints['b'].enabled = False
    if invalid == 'reserved':
        project.analysis.aliases['a'].id = 'sin'
    else:
        # A removal takes its names along, so they are put back by hand.
        alias = project.analysis.aliases['a']
        constraints = list(project.analysis.constraints.values())
        with pytest.warns(UserWarning, match='the alias a'):
            project.structure.atom_sites.remove('A')
        project.analysis.aliases.add(alias)
        for constraint in constraints:
            project.analysis.constraints.add(constraint)
        assert alias.parameter_unique_name == 'phase.atom_site.A.adp_iso', (
            'The alias names the atom that is no longer there'
        )
    destination = tmp_path / 'output'
    destination.mkdir()
    sentinel = destination / 'keep.txt'
    sentinel.write_text('caller-owned bytes')
    before = {
        p.relative_to(destination): p.read_bytes() for p in destination.rglob('*') if p.is_file()
    }
    with pytest.raises(
        (ValueError, RuntimeError), match=r'(?i)alias|reserved|unknown|parameter|constraint'
    ):
        project.save_as(destination)
    after = {
        p.relative_to(destination): p.read_bytes() for p in destination.rglob('*') if p.is_file()
    }
    assert after == before, (
        'invalid alias admission must publish no file and retain existing bytes'
    )


def test_relation_removal_restores_no_loop_bytes_and_disabled_values_stay_bare(tmp_path):
    project = engine.Project.load(MATERIALIZE(tmp_path / 'input'))
    project.save_as(tmp_path / 'before')
    project.analysis.aliases.create(id='a', param=project.structure.atom_sites[0].adp_iso)
    project.analysis.aliases.create(id='b', param=project.structure.atom_sites[1].adp_iso)
    project.analysis.constraints.create(expression='b = 2*a + 1')
    project.analysis.constraints['b'].enabled = False
    project.save_as(tmp_path / 'disabled')
    reopened = engine.Project.load(tmp_path / 'disabled')
    assert reopened.structure.atom_sites[1].adp_iso.value == pytest.approx(0.8, abs=1e-15), (
        'saving a disabled declaration must preserve its target value without applying it'
    )
    assert not reopened.analysis.constraints['b'].enabled, (
        'saving must retain the disabled declaration'
    )
    project.analysis.constraints.remove('b')
    project.analysis.aliases.remove('a')
    project.analysis.aliases.remove('b')
    project.save_as(tmp_path / 'after')
    for relative in ('analysis/analysis.edi', 'structures/phase.edi', 'experiments/bank.edi'):
        assert (tmp_path / 'before' / relative).read_bytes() == (
            tmp_path / 'after' / relative
        ).read_bytes(), (
            'removing the last declarations must restore no-loop serialization byte for byte'
        )
