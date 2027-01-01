# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence never ends worse than one fit of everything it set out to fit."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    CERIA_STANDARD,
    plain_fit,
    stage_rule_project,
)
from tools.testing.project_fixtures import fixture_project

CASE = 'pd-neut-tof_ncaf-wish'


def _load(tmp_path: Path, name: str) -> edi.Project:
    target = tmp_path / name
    shutil.copytree(fixture_project(CASE), target)
    return edi.Project.load(str(target))


def _parameter(project: edi.Project, path: str):
    """The parameter a report names, such as `structure.atom_sites[Ca].fract_x`."""
    found = project
    for part in path.split('.'):
        name, _, key = part.partition('[')
        found = getattr(found, name)
        if key and name == 'background':
            found = next(point for point in found if point.id == key.removesuffix(']'))
        elif key:
            found = found[key.removesuffix(']')]
    return found


def test_auto_fit_ends_no_worse_than_one_fit_of_its_parameters(tmp_path):
    # The app's Auto fit runs on a project with nothing selected.
    auto = _load(tmp_path, 'auto')
    for parameter in auto.free_parameters:
        parameter.free = False
    report = auto.fit_sequence()

    assert report['status'] == 'completed', 'The run gives a possible result'
    tried = {path for row in report['stages'] for path in row['tried']}
    assert not [path for path in tried if '[Ho2BaCuO5]' in path and '.cell.angle_' in path], (
        'The magnetic modes hold only at right angles, so no angle of that cell is fitted'
    )
    names = {row['path'] for row in report['parameters']}
    plain = _load(tmp_path, 'plain')
    for parameter in plain.parameters:
        parameter.free = False
    for path in names:
        _parameter(plain, path).free = True
    assert len(plain.free_parameters) == len(names), 'Both fits have the same parameters'
    # A value held at its physical limit costs what it costs; the one fit has it there too.
    for row in report['held']:
        if row['rule'] != 'undetermined':
            _parameter(plain, row['path']).value = row['value']
    fitted = plain_fit(plain, tmp_path / 'plain')
    total = fitted.reduced_chi_square * (report['n_points'] - len(names))
    # A term held as undetermined may cost four times the reduced chi-square.
    held = sum(row['rule'] == 'undetermined' for row in report['held'])
    allowed = total * 1.001 + 4 * held * fitted.reduced_chi_square
    assert report['weighted_sum_of_squares'] <= allowed, (
        'The end is as good as one fit of the parameters it fitted'
    )


def test_a_refused_fit_of_the_widths_costs_no_group(tmp_path):
    # With nothing selected, the widths of the first WISH bank run to values that are no number.
    # Its sigma_1 starts at 0, so it is fitted one group later than where it has a value.
    auto = _load(tmp_path, 'auto')
    for parameter in auto.free_parameters:
        parameter.free = False
    sigma = '[{}].instrument_profile.broad_gauss_sigma_1'
    banks = ('wish_1_10', 'wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6')
    starts = {
        name: auto.experiments[name].instrument_profile.broad_gauss_sigma_1.value for name in banks
    }
    assert list(starts.values()) == [0, 34, 30, 14, 0], 'Two of the banks start it at 0'
    report = auto.fit_sequence()

    assert report['status'] == 'completed', 'The run gives a possible result'
    rows = {row['name']: row for row in reversed(report['stages'])}
    for name, start in starts.items():
        first = 'profile.cell' if start else 'profile.shape'
        freed = [
            group
            for group in ('profile.cell', 'profile.shape')
            if any(path.endswith(sigma.format(name)) for path in rows[group]['tried'])
        ]
        assert freed[:1] == [first], 'A width that starts at 0 waits for the next group'
    assert any('engine_refusal' in row['reason'] for row in report['stages']), (
        'A fit was refused on the way'
    )
    undone = [row for row in report['stages'] if row['status'] == 'undone']
    assert all(row['accepted'] == [] and row['reason'] for row in undone), (
        'An undone group keeps nothing and says why'
    )
    kept = {row['name'] for row in report['stages'] if row['status'] in {'accepted', 'reduced'}}
    groups = {'profile.cell', 'profile.shape', 'profile.pulse', 'structure.scale'}
    assert groups | {'structure.coordinates', 'structure.displacements'} <= kept, (
        'Every group is kept'
    )


def held_gaussian_w(report):
    """The W of the one hold of the Gaussian width, which names each of its three terms."""
    rows = {
        row['path'].rpartition('.')[2]: row
        for row in report['held']
        if row['rule'] == 'physical_check:width_gauss'
    }
    named = [row['path'] for row in report['held'] if row['rule'] == 'physical_check:width_gauss']
    assert len(named) == 3 and rows.keys() == {
        'broad_gauss_u',
        'broad_gauss_v',
        'broad_gauss_w',
    }, 'The hold of the Gaussian width names U, V and W, each once'
    return rows['broad_gauss_w']


def test_the_joint_ceria_example_ends_no_higher_than_without_the_limits(tmp_path):
    # Where the sequence ended when a fit did not yet follow the limits of the model. It then ended
    # at 4.6357 instead, because a held limit correlates U and V of the standard's Gaussian width
    # and the step of its Lorentzian term was undone for that.
    without_limits = 3.6166
    case = 'pd-xray-cwl_ceo2-round-robin'
    target = tmp_path / case
    shutil.copytree(fixture_project(case), target)
    project = edi.Project.load(str(target))
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The joint sequence runs to its end'
    held = {row['path']: row['rule'] for row in report['held']}
    widths = {path: rule for path, rule in held.items() if '.broad_lorentz_' in path}
    assert not widths, 'No Lorentzian term is given up for a correlation that a limit causes'
    # With all three width terms fitted the pattern would end with a squared Gaussian width below
    # zero. That fit is the one to compare. The run ends with W tied to the others.
    row = held_gaussian_w(report)
    assert row['value'] > row['fitted'], (
        'W is higher than fitted, because a width would be lost with less'
    )
    assert row['chi_square_fitted'] <= without_limits, (
        'The limits of the model may not make the joint sequence end higher than without them'
    )
    assert row['chi_square_held'] == report['reduced_chi_square'], 'It gives the end of the run'
    # Regression pins, recorded on 25 and 27 December 2026: another path through the stages may
    # end up to 0.1 % away.
    pins = {'chi_square_fitted': 3.5962, 'chi_square_held': 3.6132}
    assert {name: row[name] for name in pins} == pytest.approx(pins, rel=1e-3), (
        'The joint sequence ends where it did when this was recorded'
    )


def test_the_sucrose_example_keeps_the_lorentzian_widths(tmp_path):
    # The sucrose example holds all its extracted intensities and fits the scale. As the peaks
    # widen, more reflections reach the range. Their free intensities used to hide the covariance
    # of a good fit, so both Lorentzian widths were given up and the sequence ended at 8.10.
    case = 'pd-xray-cwl_sucrose-11bm'
    projects = []
    for name in ('auto', 'plain'):
        shutil.copytree(fixture_project(case), tmp_path / name)
        project = edi.Project.load(str(tmp_path / name))
        for parameter in project.free_parameters:
            parameter.free = False
        projects.append(project)
    auto, one = projects
    report = auto.fit_sequence()
    assert report['status'] == 'completed', 'The sequence runs to its end'

    # The reference is one plain fit of every parameter the sequence tried, from the same start.
    tried = {path for stage in report['stages'] for path in stage['tried']}
    names = {path.rsplit('.', 1)[-1] for path in tried}
    assert {'broad_lorentz_x', 'broad_lorentz_y', 'scale'} <= names, (
        'The sequence tries both Lorentzian widths and the scale'
    )
    for parameter in one.parameters:
        parameter.free = parameter.name in names
    assert len(one.free_parameters) == len(tried), 'Both fits have the same parameters'
    plain = plain_fit(one, tmp_path / 'plain')
    assert all(row.uncertainty is not None for row in one.free_parameters), (
        'The plain fit gives every parameter an uncertainty'
    )

    for stage in report['stages']:
        if not any('.broad_lorentz_' in path for path in stage['tried']):
            continue
        # The plain fit determines both widths, so a missing covariance is no true reason.
        assert stage['status'] in {'accepted', 'reduced'} or stage['reason'].startswith((
            'negative:',
            'not_lower',
            'objective_rose',
            'undetermined:',
        )), f'{stage["tried"]} is kept or given up for a true reason, not {stage["reason"]}'
    plain_sum = plain.reduced_chi_square * (report['n_points'] - len(tried))
    # The two fits stop at slightly different points, so a tenth of a percent is allowed.
    assert report['weighted_sum_of_squares'] <= plain_sum * 1.001, (
        'The sequence ends no higher than one fit of the same parameters'
    )
    intensities = [row for row in auto.parameters if row.name == 'f_squared']
    assert intensities and not any(row.free for row in intensities), (
        'Every extracted intensity is still held after the sequence'
    )
    fitted = {row['path'].rsplit('.', 1)[-1] for row in report['parameters']}
    assert 'scale' in fitted, 'The scale is fitted in their place'


def test_the_ceria_standard_is_fitted_through_after_a_plain_fit(tmp_path):
    # The plain fit ends with a Gaussian width of zero. That limit correlates U and V, and the
    # sequence used to stop there, before the asymmetry and everything after it.
    folder = stage_rule_project(tmp_path, CERIA_STANDARD)
    project = edi.Project.load(folder)
    n_free = len(project.free_parameters)
    plain = plain_fit(project, folder)
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The sequence is not handed back'
    tried = {path.rsplit('.', 1)[-1] for row in report['stages'] for path in row['tried']}
    assert {'asym_fcj_sl', 'calib_sample_displacement'} <= tried, (
        'The aperture and the sample displacement are tried'
    )
    # The sums are compared: the sequence ends with fewer free parameters than the plain fit.
    plain_sum = plain.reduced_chi_square * (report['n_points'] - n_free)
    # With all three width terms fitted the pattern would end with a squared Gaussian width below
    # zero. That fit is the one to compare. The run ends with W tied to the others.
    row = held_gaussian_w(report)
    assert row['value'] > row['fitted'], (
        'W is higher than fitted, because a width would be lost with less'
    )
    with_it = row['chi_square_fitted'] * (report['n_points'] - report['n_free'] - 1)
    assert with_it <= plain_sum * (1 + 1e-6), 'The sequence gets no higher than the plain fit'
    assert report['weighted_sum_of_squares'] <= 1.01 * with_it, (
        'A width above zero costs no more than one percent'
    )


def test_the_joint_steel_example_is_fitted_through_after_a_plain_fit(tmp_path):
    # A Lorentzian term that the plain fit had put at 4.99 used to be held at zero, which raised
    # chi-square by a tenth, and the sequence stopped.
    case = 'pd-neut-tof_ferrite-austenite-beer_joint'
    target = tmp_path / case
    shutil.copytree(fixture_project(case), target)
    project = edi.Project.load(str(target))
    n_free = len(project.free_parameters)
    plain = plain_fit(project, target)
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The sequence is not handed back'
    # The reduced chi-square divides by the number of points less the free parameters. The stages
    # free different numbers of them, so it changes from fit to fit although the pattern does not
    # (13.68 to 13.85 here). Rwp and the weighted sum of squares only follow the pattern.
    assert max(row['rwp'] for row in report['fits']) <= plain.rwp * (1 + 1e-6), (
        'No fit of the sequence ends higher than the plain fit'
    )
    plain_sum = plain.reduced_chi_square * (report['n_points'] - n_free)
    assert report['weighted_sum_of_squares'] <= plain_sum * (1 + 1e-6), (
        'The sequence ends no higher than the plain fit'
    )


def test_the_final_fit_keeps_one_displacement_for_a_shared_site(tmp_path):
    # La and Ba share a site. Without the example's own relation, each fit must tie them.
    case = 'pd-neut-cwl_lbco-hrpt'
    target = tmp_path / case
    shutil.copytree(fixture_project(case), target)
    project = edi.Project.load(str(target))
    project.analysis.constraints.remove('biso_Ba')
    for parameter in project.free_parameters:
        parameter.free = False
    sites = {site.id: site for site in project.structures['lbco'].atom_sites}
    sites['La'].adp_iso.free = True
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    assert len(report['relations_added']) == 1
    values = {site.id: site.adp_iso.value for site in project.structures['lbco'].atom_sites}
    assert values['La'] != 0.5
    assert values['Ba'] == values['La']
    # The following peer is not a direction of its own: no Tried list names it, while every
    # Accepted and every retry's removed direction is one the stage tried (ADR-0124).
    rows = [stage for stage in report['stages'] if stage['status'] != 'skipped']
    for row in rows:
        assert 'structure.atom_sites[Ba].adp_iso' not in row['tried'], row['name']
        assert set(row['accepted']) <= set(row['tried']), row['name']
        assert set(row.get('retry_removed') or []) <= set(row['tried']), row['name']
    first = report['stages'][0]
    assert (first['name'], first['tried']) == (
        'first_fit',
        ['structure.atom_sites[La].adp_iso'],
    ), 'The fit of what is marked has the one displacement the two atoms share'


def test_the_diamond_example_ends_as_low_as_fullprof(tmp_path):
    copied = tmp_path / 'project'
    shutil.copytree(fixture_project('pd-neut-tof_diamond-dream_basic'), copied)
    project = edi.Project.load(str(copied))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The run ends with a result'
    # FullProf fits the same 1948 points with 15 parameters and prints 18.1 (PROVENANCE.md of the
    # example).
    assert report['n_points'] == 1948, 'The fit has as many points as that of FullProf'
    assert report['weighted_sum_of_squares'] <= 1.01 * 18.1 * (1948 - 15), (
        "The end is no more than one percent above FullProf's"
    )


@pytest.mark.parametrize(
    'fixed_wavelength', [True, False], ids=['fixed-wavelength', 'free-wavelength']
)
def test_no_dataset_of_a_joint_fit_pays_for_the_other(tmp_path, fixed_wavelength):
    # PbSO4 fitted with more weight on the neutron pattern, then with even weights. The laboratory
    # pattern would gain more than the neutron pattern loses, but no dataset may lose 2 percent.
    def prepare_neutron_wavelength(project):
        # The example's original fixed wavelength makes the two patterns compete.
        wavelength = project.experiments['d1a'].instrument.setup_wavelength
        if fixed_wavelength:
            wavelength.value = 1.91
            wavelength.free = False
        else:
            assert wavelength.free, 'The shipped comparison starts with the wavelength free'

    copied = tmp_path / 'project'
    shutil.copytree(fixture_project('pd-neut-xray-cwl_pbso4-d1a-lab'), copied)
    project = edi.Project.load(str(copied))
    neutron, laboratory = project.experiments
    neutron.dataset_weight, laboratory.dataset_weight = 0.6, 0.4
    prepare_neutron_wavelength(project)
    begun = {bank.name: bank.chi_square for bank in plain_fit(project, copied).banks}
    neutron.dataset_weight = laboratory.dataset_weight = 0.5
    prepare_neutron_wavelength(project)
    report = project.fit_sequence()

    shutil.copytree(fixture_project('pd-neut-xray-cwl_pbso4-d1a-lab'), tmp_path / 'even')
    even = edi.Project.load(str(tmp_path / 'even'))
    prepare_neutron_wavelength(even)
    evenly = {bank.name: bank.chi_square for bank in plain_fit(even, tmp_path / 'even').banks}
    if fixed_wavelength:
        assert evenly['d1a'] > 1.02 * begun['d1a'] and sum(evenly.values()) < sum(
            begun.values()
        ), 'One fit with even weights lowers the sum, and the neutron pattern pays for it'
    else:
        assert begun['d1a'] < evenly['d1a'] <= 1.02 * begun['d1a'] and (
            sum(evenly.values()) < sum(begun.values())
        ), 'With the wavelength free, the even fit improves the sum within the bank allowance'
        assert any(
            row['path'] == 'experiments[d1a].instrument.setup_wavelength'
            for row in report['parameters']
        ), 'The Auto fit comparison also varies the shipped free wavelength'
    ended = {bank['name']: bank['chi_square'] for bank in report['banks']}
    assert all(ended[name] <= 1.02 * begun[name] for name in begun), (
        'Neither pattern ends more than 2 percent above where it began'
    )


def test_the_difference_pattern_of_ceb6_ends_no_higher_than_before(tmp_path):
    case = 'pd-neut-cwl_ceb6-d20'
    copied = tmp_path / case
    shutil.copytree(fixture_project(case), copied)
    project = edi.Project.load(str(copied))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    # A peak mixing outside 0 to 1 is brought to its limit, at no angle more than that.
    assert (report['status'], report['warnings']) == ('completed', []), (
        'Nothing in the result is impossible'
    )
    bank = project.experiments[0]
    profile = bank.peak_profile
    angles = [
        angle
        for angle, status in zip(bank.data.two_theta, bank.data.calc_status, strict=True)
        if status == 'incl'
    ]
    for angle in (min(angles), max(angles)):
        share = profile.mixing_eta_0.value + profile.mixing_eta_1.value * angle
        assert -1e-9 <= share <= 1 + 1e-9, 'The peak shape is possible at every fitted angle'
    assert not report['project_restored'], 'The project has that result'
    # A plain fit with the mixing tied to 0 at the last fitted angle ends at 2.1008.
    assert report['reduced_chi_square'] <= 1.01 * 2.1008, 'The end is within 1 % of that plain fit'
