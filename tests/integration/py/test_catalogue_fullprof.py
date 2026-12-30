"""Same-start independent patterns and the durable external reference inventory."""

import copy
import hashlib
import json
import math
import re
from decimal import Decimal
from pathlib import Path

import edi
import numpy as np
import pytest
from edi import verification

from tests.fixtures import experiment_blocks
from tests.fixtures.example_catalogue.fullprof_hold_references import retained_quantities
from tests.fixtures.example_catalogue.fullprof_profile import read_profile
from tests.fixtures.metadata_transition import descent_sources, schema_six_inputs, task_inputs
from tests.fixtures.metadata_transition.source_bytes import read_previous
from tests.integration.py.test_example_catalogue import REFERENCE_SELECTED as SELECTED
from tools.testing.project_fixtures import FIXTURES, fixed_source_path

ROOT = Path(__file__).resolve().parents[3]
CLI = ROOT / FIXTURES
SINGLE_CRYSTAL = {
    'sc-neut-cwl_tb2ti2o7-heidi',
    'sc-neut-cwl_pr2nio4-5c2',
    'sc-neut-tof_taurine-senju',
}
MODEL_GAP = 'sc-neut-cwl_tb2ti2o7-heidi'
# The four original cases plus LMO separate crysta's continuous FCJ integral
# from FullProf's intentionally different Prof_Val ladder.
ASYMMETRY_OFF_CASES = {
    'pd-neut-cwl_lmo-echidna',
    'pd-neut-cwl_hs-hrpt',
    'pd-neut-cwl_yalo3-al2o3-spodi',
    'pd-neut-xray-cwl_pbso4-d1a-lab',
    'pd-xray-cwl_latp-bm01_scan',
}
# This project frees the neutron wavelength, which FullProf's fits hold.
FREE_WAVELENGTH_CASE = 'pd-neut-xray-cwl_pbso4-d1a-lab'
# The October 24 correction applies only to this template variant.
LATP_CASE = 'pd-xray-cwl_latp-bm01_scan'
LATP_CELL_PINS = {
    'param.alpo4_c2221.cell_length_a.value',
    'param.alpo4_c2221.cell_length_b.value',
    'param.alpo4_c2221.cell_length_c.value',
    'param.alpo4_p63mc.cell_length_a.value',
    'param.alpo4_p63mc.cell_length_c.value',
}
LATP_REGRESSION_PINS = LATP_CELL_PINS | {'param.latp.P1.adp_iso.value'}
BOUND_RECORD = json.loads(
    (ROOT / 'tests/fixtures/example_catalogue/comparison-bounds.json').read_text()
)
COMPARISON_BOUNDS = BOUND_RECORD['cases']


def reference_home(case):
    home = 'verification' if case.endswith('_simulation') else 'fitting'
    return ROOT / f'knowledge/{home}/fullprof' / case


def reference(case):
    path = reference_home(case) / 'reference.json'
    assert path.is_file(), 'Each catalogue case needs its own independently calculated start'
    return json.loads(path.read_text())


def sha256(path):
    return hashlib.sha256(read_previous(path)).hexdigest()


@pytest.mark.parametrize('case', SELECTED)
def test_fullprof_reference_binds_all_committed_start_inputs_and_outputs(case):
    home = reference_home(case)
    record = reference(case)
    assert record['program'] == 'FullProf' and record['same_start'], (
        'Reference provenance must name FullProf and the exact unmodified start'
    )
    project = ROOT / fixed_source_path(record['start_project'])
    descent_sources.check_current(case, ROOT, examples=FIXTURES)
    inputs = {
        p.relative_to(project).as_posix(): sha256(p)
        for p in experiment_blocks.source_files(project)
        if p.suffix == '.edi'
    }
    assert record['project_sha256'] == inputs, (
        'Every structure, experiment, free flag and constraint must match the referenced start'
    )
    if case not in SINGLE_CRYSTAL:
        assert record['staging'] == 'none', (
            'A staged fit cannot claim agreement from the user start'
        )
    pins = record['artifacts_sha256']
    assert 'start.pcr' in pins and any(p.endswith('.prf') for p in pins), (
        'A reference requires the committed calculation input and actual FullProf output'
    )
    if case in SINGLE_CRYSTAL:
        assert set(pins) == {
            'start.pcr',
            'start.int',
            'fit.pcr',
            'fit.out',
            'fit.sum',
            'fit.prf',
            'run.log',
        }, (
            'Single-crystal provenance must bind the actual reflection input and '
            'complete F-squared fit outputs'
        )
    for name, digest in pins.items():
        assert sha256(home / name) == digest, (
            'Every external output must retain its provenance pin'
        )
    provenance = home / 'PROVENANCE.md'
    assert provenance.is_file(), (
        'Every FullProf project needs a human-readable reproduction record'
    )
    assert 'fp2k' in provenance.read_text() and '8.40' in provenance.read_text(), (
        'The reference must identify the executable version and authoring invocation'
    )


@pytest.mark.parametrize('case', [case for case in SELECTED if case not in SINGLE_CRYSTAL])
def test_fullprof_fixed_start_agrees_before_fitting_can_absorb_a_mapping_error(case):
    record = reference(case)
    project = edi.Project.load(ROOT / fixed_source_path(record['start_project']))
    comparisons = []
    for index, bank in enumerate(record['banks'], 1):
        suffix = '' if len(record['banks']) == 1 else f'_{index}'
        path = reference_home(case) / f'start{suffix}.prf'
        assert path.is_file(), 'Every bank needs an all-fixed start profile from FullProf'
        x, expected = read_profile(path)
        assert len(x) > 10 and np.isfinite(expected).all(), (
            'The independent pattern must contain finite observations across its fitted range'
        )
        experiment = project.experiments[bank]
        verification.set_reference_as_measured(experiment, x, expected)
        project.calculate()
        actual = np.asarray(experiment.data.intensity_calc)
        assert actual.shape == expected.shape, 'The compared patterns must use the same grid'
        included = np.ones(len(x), dtype=bool)
        for low, high in experiment.excluded_regions:
            included &= (x < low) | (x > high)
        # FullProf's printed x precision can round the first included point into an exclusion.
        # Compare the intersection of the independently printed grid and the declared mask.
        assert included.any(), 'The compared grid must retain included observations'
        comparisons.append((bank, expected[included], actual[included]))
    verification.assert_patterns_agree(comparisons)


@pytest.mark.parametrize(
    'case',
    [case for case in SELECTED if not case.endswith('_simulation') and case not in SINGLE_CRYSTAL],
)
def test_measured_reference_has_a_fit_and_its_fitted_fixed_twin(case):
    record = reference(case)
    home = reference_home(case)
    twin = ROOT / 'knowledge/verification/fullprof' / case
    assert record['scope'] == ('template' if '_scan' in case else 'fit'), (
        'A scan reference claims only its selected template, never the other scan files'
    )
    assert record['converged'], 'A finite converged external fit is required for a minimum claim'
    assert record['fit_output_complete'], 'An unsuccessful external fit leaves this case open'
    for name in ['fit.pcr', 'fit.new', 'fit.sum']:
        assert (home / name).is_file(), 'The fitting reference must retain its input and result'
    text = (home / 'fit.pcr').read_text()
    control = re.search(r'^!Ipr .+\n(.+)', text, re.MULTILINE)
    if control and 'Mat Pcr' in control[0]:
        assert control[1].split()[4] == '2', 'FullProf must preserve a separate fitted .new result'
    else:
        assert re.search(r'^!Mat Pcr.+\n\S+ 2 ', text, re.MULTILINE), (
            'Joint FullProf inputs must also retain their fitted .new result'
        )
    assert int(re.search(r'(\d+) !Number of refined parameters', text)[1]) == record['n_free'], (
        'The recorded free count must describe the actual fitting input'
    )
    assert (twin / 'fixed.pcr').is_file(), 'Every fitted reference needs an all-fixed twin'
    assert re.search(
        r'^\s*0\s+!Number of refined parameters', (twin / 'fixed.pcr').read_text(), re.MULTILINE
    ), 'The twin must calculate at the fitted state with no active variables'
    for name, digest in record['twin_artifacts_sha256'].items():
        assert sha256(twin / name) == digest, (
            'Every fitted fixed-twin artifact must retain its pin'
        )
    for index in range(1, len(record['banks']) + 1):
        suffix = '' if len(record['banks']) == 1 else f'_{index}'
        profile = twin / f'fixed{suffix}.prf'
        assert profile.is_file(), 'The fitted twin must produce a profile for every bank'
        _, values = read_profile(profile)
        assert np.isfinite(values).all(), 'A failed external calculation is not a reference'


def test_diffraction_library_tch_witness_uses_the_same_simulation_model():
    home = ROOT / 'knowledge/comparison/pd-neut-cwl_lbco_simulation/diffraction-lib'
    metadata = home / 'reference.json'
    assert metadata.is_file(), 'The TCH comparison needs a frozen diffraction-lib calculation'
    source = json.loads(metadata.read_text())
    assert source['program'] == 'diffraction-lib' and source['model_compatible'], (
        'The comparable TCH witness must identify its independent program and model'
    )
    profile = home / 'start.npz'
    assert sha256(profile) == source['artifacts_sha256']['start.npz'], (
        'The diffraction-lib witness must retain its independent calculated profile'
    )
    values = np.load(profile)
    project = edi.Project.load(CLI / 'pd-neut-cwl_lbco_simulation/project')
    verification.set_reference_as_measured(project.experiment, values['x'], values['calculated'])
    project.calculate()
    verification.assert_patterns_agree([
        ('TCH', values['calculated'], np.asarray(project.experiment.data.intensity_calc))
    ])


@pytest.mark.parametrize(
    'case',
    [
        'pd-xray-cwl_pbso4-lab',
        'pd-neut-xray-cwl_pbso4-d1a-lab',
        'pd-neut-cwl_hs-hrpt',
        'pd-neut-cwl_yalo3-al2o3-spodi',
        'pd-xray-cwl_latp-bm01_scan',
    ],
)
def test_diffraction_library_marks_the_beba_model_gap_instead_of_comparing_minima(case):
    path = ROOT / 'knowledge/comparison' / case / 'diffraction-lib/reference.json'
    assert path.is_file(), 'Every comparison row needs an explicit model compatibility record'
    source = json.loads(path.read_text())
    assert not source['model_compatible'] and source['reason'].strip(), (
        'The TCH-versus-mixing-eta BeBa gap must be named before reporting fit agreement'
    )


def assert_shared_references(values, source, regression_pins=frozenset()):
    project = ROOT / fixed_source_path(source['start_project'])
    structures = len(list((project / 'structures').glob('*.edi')))
    expected = {}
    for unique, code in source['parameter_codes'].items():
        if not code:
            continue
        if '.cell.' in unique:
            structure, field = unique.split('.cell.')
            label = 'cell_' + field
        elif '.atom_site.' in unique:
            structure, field = unique.split('.atom_site.')
            site, attribute = field.split('.')
            if attribute not in {'fract_x', 'fract_y', 'fract_z', 'adp_iso'}:
                continue
            label = site + '.' + attribute
        else:
            continue
        prefix = structure + '.' if structures > 1 else ''
        expected['param.' + prefix + label + '.value'] = source['fullprof_parameters'][str(code)][
            'value'
        ]
    shared = {name: spec for name, spec in values.items() if name.startswith('param.')}
    assert shared and shared.keys() == expected.keys(), (
        'Every shared fitted value must be present exactly once in its comparison model'
    )
    for name, spec in shared.items():
        if name in regression_pins:
            assert spec.get('kind') == 'regression-pin', (
                'Only the six decided LATP template values are explicitly labelled regression pins'
            )
            assert isinstance(spec['value'], (int, float)) and math.isfinite(spec['value']), (
                'Every labelled LATP regression pin requires a finite numeric value'
            )
        else:
            assert spec.get('kind') == 'reference', (
                'Shared fitted values remain independent references '
                'outside the exact six-value exception'
            )
            assert spec['value'] == expected[name], (
                'Each shared fitted value must equal its independent FullProf parameter'
            )
        assert (
            spec['tol_rel'] is None
            and spec['tol_abs'] is not None
            and math.isfinite(spec['tol_abs'])
            and spec['tol_abs'] > 0
        ), 'Shared fitted values require finite positive absolute uncertainty bounds'


def assert_comparison_disposition(case, expected):
    groups = {'default': expected}
    groups.update(expected.get('variants', {}))
    assert groups.keys() == COMPARISON_BOUNDS[case].keys(), (
        'The comparison retains its complete declared model and variant inventory'
    )
    for group, block in groups.items():
        disposition = case == LATP_CASE and group == 'asymmetry-off'
        status = block.get('status') if disposition else block.get('status', 'done')
        assert status == 'done', (
            'The stricter Shift/s.u. retake converges for LATP as well as every other unit; '
            'the LATP alternate must explicitly retain its newly recorded done status'
        )
        frozen = COMPARISON_BOUNDS[case][group]
        values = block['quantities']
        assert values.keys() == frozen.keys(), (
            'Every comparison quantity remains present across the case-specific disposition'
        )
        for name, spec in values.items():
            bounds = {key: spec[key] for key in ('tol_abs', 'tol_rel')}
            if (
                case == 'pd-neut-cwl_lmo-echidna'
                and group == 'asymmetry-off'
                and name.startswith('param.')
            ):
                derivation = BOUND_RECORD['lmo_bound_derivation']
                assert (
                    derivation['model'] == 'asymmetry-off' and derivation['sigma_multiple'] == 2
                ), 'The decided LMO model retains the unchanged two-sigma comparison policy'
                assert Decimal(str(bounds['tol_abs'])) == 2 * Decimal(
                    derivation['uncertainties'][name]
                ), 'Each frozen LMO bound equals twice its independently checked same-model s.u.'
            if disposition and name in LATP_REGRESSION_PINS:
                assert (
                    bounds['tol_rel'] is None
                    and bounds['tol_abs'] is not None
                    and math.isfinite(bounds['tol_abs'])
                    and 0 < bounds['tol_abs'] <= frozen[name]['tol_abs']
                ), 'The six labelled LATP pins require an explicit unrelaxed numeric bound'
            else:
                assert bounds == frozen[name], (
                    'Every bound equals its frozen source or decided same-model derivation'
                )
    if case == LATP_CASE:
        assert expected['source']['provenance'] == 'PROVENANCE.md', (
            'The minor-phase disposition must point to its own committed provenance explanation'
        )


def assert_latp_provenance(reason):
    reason = reason.casefold().replace('₄', '4')
    assert all(
        word in reason
        for word in ('alpo4', 'cell', 'fullprof', 'regression', 'max_iter', 'crysta')
    ) and any(word in reason for word in ('lower', 'better')), (
        'The provenance explains the minor-phase minimum gap and the engine-limited fit status'
    )
    assert re.search(r'\b(?:limit|cap)\b[^.]{0,60}\b(?:two|2)\b[^.]{0,30}\bresum', reason), (
        'The provenance describes crysta stopping after its limit of two resumed descents'
    )
    assert re.search(
        r'\b(?:so|therefore|hence)\b[^.]{0,100}\b(?:status|ends?)\b[^.]{0,40}\bmax_iter\b', reason
    ), 'The provenance connects the two-resume cap to the expected max_iter status'
    assert 're-pinned 2026-11-07' in reason and '4643af79' in reason, (
        'The LATP status change must name its stricter Shift/s.u. retake and engine source'
    )
    assert 'full undamped step' in reason and re.search(
        r'now converges[\s\S]*expected status is `done`', reason
    ), 'The LATP retake explicitly records convergence under the undamped-step stop test'


def test_latp_disposition_provenance_names_the_resume_cap():
    reason = (CLI / LATP_CASE / 'PROVENANCE.md').read_text()
    assert_latp_provenance(reason)


def _assert_cosio_hold_y(case):
    name = 'docs/user/cli/' + case + '/project/experiments/d20.edi'
    row = task_inputs.rows()[name]
    before, after = (task_inputs.archived(row[key]) for key in ('before_sha256', 'after_sha256'))
    assert row['source_commit'] == 'b9bdbf9a2', (
        'The one-driver free-count change belongs only to the declared Hold-Y scan edit'
    )
    assert b'_peak.broad_lorentz_y 0.01()\n' in before and (
        b'_peak.broad_lorentz_y 0.0114\n' in after
    ), 'The independent source transition removes exactly the one free Y driver'
    input_file = ROOT / fixed_source_path(name)
    raw = input_file.read_bytes()
    task_inputs.previous_bytes(name, schema_six_inputs.previous_profile_bytes(name, raw))
    project = edi.Project.load(input_file.parent.parent)
    width = project.experiment.instrument_profile.broad_lorentz_y
    assert width.value == 0.0114 and not width.free, (
        'The declared fixed scan Y stays fixed on the instrument'
    )


def wavelength_held_record(expected):
    """The record with the fit FullProf made as well in place of the project's own fit."""
    own, variants = expected['quantities'], dict(expected['variants'])
    held = variants.pop('wavelength-held', {})
    assert held.keys() == {'quantities'}, (
        'A project that frees a wavelength is compared with FullProf on a fit that holds it'
    )
    compared = held['quantities']
    assert own.keys() == {'n_free', 'rwp', 'iterations', 'reduced_chi_square'} and all(
        spec['kind'] == 'regression-pin' for spec in own.values()
    ), 'A fit that FullProf did not make holds only its four results, marked as regression pins'
    assert own['n_free']['value'] == compared['n_free']['value'] + 1, (
        'The project frees the one wavelength beside the values that FullProf fitted'
    )
    for name in ('rwp', 'reduced_chi_square'):
        assert own[name]['value'] < compared[name]['value'], (
            f'One more free value cannot make the fit worse: {name}'
        )
    bounds = {name: (spec['tol_abs'], spec['tol_rel']) for name, spec in own.items()}
    assert bounds == {
        'n_free': (0.0, None),
        'rwp': (None, 1e-6),
        'iterations': (0.0, None),
        'reduced_chi_square': (1e-6, None),
    }, "The pins of the project's own fit keep their narrow bounds"
    return {**expected, 'quantities': compared, 'variants': variants}


def assert_cli_expectations(case, expected):
    if case == FREE_WAVELENGTH_CASE:
        expected = wavelength_held_record(expected)
    values = retained_quantities(case, expected['quantities'])
    expected = {**expected, 'quantities': values}
    source = reference(case)
    if case in SINGLE_CRYSTAL:
        assert_single_crystal_expectations(case, expected, source)
        return
    assert expected.get('template', False) == ('_scan' in case), (
        'A scan compares its template single fit; ordinary cases cannot substitute a template'
    )
    assert source['converged'], 'A nonconvergent external attempt cannot supply minimum references'
    assert values['n_free']['kind'] == 'reference', (
        'The shared free count is an external reference'
    )
    free_count = source['n_free']
    if case == 'pd-neut-cwl_cosio-d20_scan':
        _assert_cosio_hold_y(case)
        free_count -= 1
    assert values['n_free']['value'] == free_count, (
        'The free count retains the independent reference, minus only the declared fixed Y driver'
    )
    assert values['rwp']['kind'] == 'reference', 'Rwp must be identified as an external reference'
    assert values['rwp']['value'] == pytest.approx(source['r_wp'], rel=1e-3), (
        'The executing Rwp reference must come from the same-start FullProf output'
    )
    assert values['rwp']['tol_rel'] == 0.05, (
        'Rwp must retain the agreed five-percent relative bound'
    )
    assert values['rwp']['tol_abs'] is None, (
        'The five-percent Rwp bound cannot be overridden by an absolute tolerance'
    )
    for name in ['reduced_chi_square', 'iterations']:
        assert values[name]['kind'] == 'regression-pin', (
            'Solver-specific terminal quantities must be identified as regression pins'
        )
    variants = expected.get('variants', {})
    if case in ASYMMETRY_OFF_CASES:
        assert 'asymmetry-off' in variants, (
            'Each decided asymmetry comparison requires its explicit asymmetry-off variant'
        )
        assert not any(name.startswith('param.') for name in values), (
            'The full asymmetry model compares factors; shared values belong to asymmetry-off'
        )
        home = reference_home(case) / 'asymmetry-off'
        off = json.loads((home / 'reference.json').read_text())
        assert (
            off['program'] == 'FullProf'
            and off['converged']
            and off['scope'] == 'asymmetry-off fit'
            and off['start_project'] == source['start_project']
        ), 'The alternate values require a converged FullProf asymmetry-off fit of this start'
        pattern = (
            r'Parameter number\s+(\d+)\s*:\s+(\S+)\s+([-+\d.Ee]+)'
            r'\s*\(\s*\+/-\s*([-+\d.Ee]+)'
        )
        table = {
            index: {'symbol': symbol, 'value': float(value), 'uncertainty': float(sigma)}
            for index, symbol, value, sigma in re.findall(pattern, (home / 'fit.out').read_text())
        }
        assert table and off['fullprof_parameters'] == table, (
            'The asymmetry-off parameter reference must retain the actual FullProf output table'
        )
        alternate = variants['asymmetry-off']['quantities']
        assert alternate['n_free']['kind'] == 'reference', (
            'The asymmetry-off free count remains an independent reference'
        )
        assert alternate['n_free']['value'] == off['n_free'], (
            'The asymmetry-off free count must describe its own FullProf fit'
        )
        for name in ['reduced_chi_square', 'iterations']:
            assert alternate[name]['kind'] == 'regression-pin', (
                'The asymmetry-off solver terminal quantities remain labelled regression pins'
            )
        assert_shared_references(
            alternate, off, LATP_REGRESSION_PINS if case == LATP_CASE else frozenset()
        )
    else:
        assert 'asymmetry-off' not in variants, (
            'Only the five decided cases may move shared values to an asymmetry-off comparison'
        )
        assert_shared_references(values, source)
    assert_comparison_disposition(case, expected)


def single_crystal_parameters(home):
    text = (home / 'fit.out').read_text(encoding='latin-1')
    rows = re.findall(
        r'->\s+Parameter number\s+(\d+)\s*:\s+(\S+)\s+(\S+)\s*\(\s*\+/-\s+(\S+)\s*\)', text
    )
    return {
        number: {'symbol': symbol, 'value': float(value), 'uncertainty': float(su)}
        for number, symbol, value, su in rows
    }


@pytest.mark.parametrize('case', sorted(SINGLE_CRYSTAL))
def test_single_crystal_reference_retains_its_actual_f_squared_fit_report(case):
    home, record = reference_home(case), reference(case)
    output = (home / 'fit.out').read_text(encoding='latin-1')
    summary = (home / 'fit.sum').read_text(encoding='latin-1')
    assert (
        record['scope'] == 'fit'
        and record['converged']
        and 'Convergence reached at this CYCLE' in output
    ), (
        'Single-crystal minima must be actual converged fits of their bound '
        'start, not powder fixed-twin claims'
    )
    pcr = (home / 'fit.pcr').read_text(encoding='latin-1').splitlines()
    index = next(i for i, line in enumerate(pcr) if line.startswith('!Job'))
    options = dict(
        zip(pcr[index].lstrip('!').split(), map(int, pcr[index + 1].split()), strict=True)
    )
    assert options['Cry'] == 1 and abs(options['Job']) == 1, (
        'The FullProf single-crystal input must select integrated F-squared observations'
    )
    profile = (home / 'fit.prf').read_text(encoding='latin-1').splitlines()
    assert all(label in profile[1] for label in ['Gobs', 'Gcal', 'Sigma', 'h', 'k', 'l']), (
        'The single-crystal profile must report observed/calculated '
        'integrated intensities, uncertainties and indices'
    )
    data = np.loadtxt(home / 'fit.prf', skiprows=2)
    assert (
        data.shape == (record['n_points_fitted'], 9)
        and np.isfinite(data).all()
        and (data[:, 3] > 0).all()
    ), (
        'Every fitted reflection must retain a finite F-squared report row '
        'with positive measurement uncertainty'
    )
    assert np.array_equal(data[:, 5:8], np.rint(data[:, 5:8])), (
        'Every reported reflection must retain integer Miller indices'
    )
    assert record['n_points_fitted'] == int(
        re.search(r'Nobserv \(I>n\*sigma\):\s+(\d+)', output)[1]
    ), 'The reference count must come from FullProf actual fitted observations'
    assert record['n_free'] == len(single_crystal_parameters(home)), (
        'The free count must cover the actual FullProf parameter table'
    )
    assert record['r_wp'] == float(re.findall(r'RF2w-factor :\s+(\S+)', summary)[-1]) / 100, (
        'The single-crystal weighted factor must retain FullProf RF2w as a fraction'
    )
    assert record['chi2'] == float(
        re.findall(r'Global user-weigthed Chi2 \(Bragg contrib\.\):\s+(\S+)', summary)[-1]
    ), 'The external single-crystal chi-square must retain the actual summary value'


@pytest.mark.parametrize('case', sorted(SINGLE_CRYSTAL))
def test_single_crystal_parameters_retain_fullprof_values_and_independent_report_units(case):
    record = reference(case)
    parameters = single_crystal_parameters(reference_home(case))
    assert record['fullprof_parameters'] == parameters, (
        'Every external parameter and uncertainty must match the actual final FullProf table'
    )
    project = ROOT / fixed_source_path(record['start_project'])
    structure = next((project / 'structures').glob('*.edi')).read_text()
    axes = [
        float(re.search(r'_cell\.length_' + axis + r'\s+(\S+)', structure)[1]) for axis in 'abc'
    ]
    expected = {}
    for item in parameters.values():
        symbol = item['symbol']
        factor = 1.0
        if match := re.fullmatch(r'Scale(\d+)', symbol):
            label = 'senju_' + match[1] + '.scale' if case.endswith('senju') else 'scale'
            factor = 64.0 if case.endswith('5c2') else 1.0
        elif match := re.fullmatch(r'Ext([123])', symbol):
            label = (
                'fullprof_extinction_1'
                if case == MODEL_GAP
                else 'senju_1.coefficient_' + {'1': '11', '2': '22', '3': '33'}[match[1]]
            )
        elif match := re.fullmatch(r'([XYZ])_(\w+)', symbol):
            label = match[2] + '.fract_' + match[1].lower()
        elif match := re.fullmatch(r'Biso_(\w+)', symbol):
            label = match[1] + '.adp_iso'
        else:
            match = re.fullmatch(r'bet([123])([123])_(\w+)', symbol)
            assert match, (
                'Every FullProf parameter family must have an explicit report-unit mapping'
            )
            i, j = int(match[1]) - 1, int(match[2]) - 1
            label = match[3] + '.adp_' + match[1] + match[2]
            if not case.endswith('senju'):
                assert all(
                    float(re.search(r'_cell\.angle_' + angle + r'\s+(\S+)', structure)[1]) == 90
                    for angle in ['alpha', 'beta', 'gamma']
                ), 'The orthogonal beta-to-B/U conversion must refuse a nonorthogonal cell'
                factor = (
                    4 * axes[i] * axes[j]
                    if case.endswith('5c2')
                    else axes[i] * axes[j] / (2 * math.pi**2)
                )
        expected[label] = {key: item[key] * factor for key in ['value', 'uncertainty']}
    assert (
        len(expected) == len(parameters) and record['report_values'].keys() == expected.keys()
    ), 'The report mapping must cover every independently printed parameter exactly once'
    for label, values in expected.items():
        assert record['report_values'][label] == pytest.approx(values, rel=1e-14, abs=1e-15), (
            'FullProf betas and occupancy-normalised scales must use the '
            'independent project-unit conversion'
        )


def assert_single_crystal_expectations(case, expected, record):
    values = expected['quantities']
    assert all(
        isinstance(spec['value'], (int, float)) and math.isfinite(spec['value'])
        for spec in values.values()
    ), 'Single-crystal references and regression pins must contain finite numerical values'
    assert not expected.get('variants') and not expected.get('template', False), (
        'Single-crystal examples compare their own fitted model, not powder templates or variants'
    )
    assert bool(record.get('models_differ')) == (case == MODEL_GAP), (
        'Only the recorded Tb extinction mismatch may replace independent '
        'comparisons with regression pins'
    )
    if case == MODEL_GAP:
        assert (
            'extinction' in record['models_differ'].lower()
            and 'regression' in expected['source']['engine'].lower()
        ), (
            'The Tb comparison must name its incompatible extinction model and '
            'label the engine pins'
        )
        assert all(spec['kind'] == 'regression-pin' for spec in values.values()), (
            'An incompatible FullProf model must never be presented as numerical agreement'
        )
    else:
        assert values.keys() == {'n_free', 'rwp', 'iterations', 'reduced_chi_square'} | {
            'param.' + label + '.value' for label in record['report_values']
        }, 'Every comparable single-crystal report value must be included exactly once'
        assert (
            values['n_free']['kind'] == 'reference'
            and values['n_free']['value'] == record['n_free']
        ), 'Comparable single-crystal free counts must come from FullProf'
        assert values['rwp']['kind'] == 'reference' and values['rwp']['value'] == record['r_wp'], (
            'Comparable single-crystal weighted factors must come from FullProf RF2w'
        )
        for label, item in record['report_values'].items():
            spec = values['param.' + label + '.value']
            assert spec['kind'] == 'reference' and spec['value'] == item['value'], (
                'Every comparable single-crystal fitted value must retain its '
                'independent FullProf reference'
            )
            assert (
                spec['tol_rel'] is None and math.isfinite(spec['tol_abs']) and spec['tol_abs'] > 0
            ), (
                'Shared single-crystal values must retain finite positive absolute '
                'uncertainty bounds'
            )
        assert all(
            values[name]['kind'] == 'regression-pin'
            for name in ['iterations', 'reduced_chi_square']
        ), 'Solver-specific single-crystal terminal results must stay labelled regression pins'
    assert_comparison_disposition(case, expected)


@pytest.mark.parametrize(
    'escape',
    [
        'missing-value',
        'changed-value',
        'relabelled-value',
        'relaxed-bound',
        'wrong-free-count',
        'wrong-factor',
        'fake-model-gap',
        'unlabelled-model-gap',
    ],
)
def test_single_crystal_comparison_refuses_reference_and_model_gap_escapes(escape):
    case = MODEL_GAP if escape == 'unlabelled-model-gap' else 'sc-neut-cwl_pr2nio4-5c2'
    expected = json.loads((CLI / case / 'expected.json').read_text())
    record = reference(case)
    assert_single_crystal_expectations(case, expected, record)
    bad = copy.deepcopy(expected)
    source = copy.deepcopy(record)
    shared = next((name for name in bad['quantities'] if name.startswith('param.')), None)
    if escape == 'missing-value':
        del bad['quantities'][shared]
    elif escape == 'changed-value':
        bad['quantities'][shared]['value'] += 1
    elif escape == 'relabelled-value':
        bad['quantities'][shared]['kind'] = 'regression-pin'
    elif escape == 'relaxed-bound':
        bad['quantities'][shared]['tol_abs'] *= 2
    elif escape == 'wrong-free-count':
        bad['quantities']['n_free']['value'] += 1
    elif escape == 'wrong-factor':
        bad['quantities']['rwp']['value'] *= 100
    elif escape == 'fake-model-gap':
        source['models_differ'] = 'different'
    else:
        bad['quantities']['rwp']['kind'] = 'reference'
    with pytest.raises(AssertionError):
        assert_single_crystal_expectations(case, bad, source)


@pytest.mark.parametrize('case', [case for case in SELECTED if not case.endswith('_simulation')])
def test_cli_fit_expectations_retain_independent_factors_and_reference_kinds(case):
    path = CLI / case / 'expected.json'
    assert path.is_file(), 'Every measured example must execute against an expected-result record'
    assert_cli_expectations(case, json.loads(path.read_text()))
    if case == 'pd-neut-cwl_lmo-echidna':
        for name in BOUND_RECORD['lmo_bound_derivation']['uncertainties']:
            altered = json.loads(path.read_text())
            altered['variants']['asymmetry-off']['quantities'][name]['tol_abs'] *= 1.01
            with pytest.raises(AssertionError, match='bound'):
                assert_cli_expectations(case, altered)


def test_a_freed_wavelength_keeps_the_fullprof_comparison():
    path = CLI / FREE_WAVELENGTH_CASE / 'expected.json'
    expected = json.loads(path.read_text())
    changes = [
        ('quantities', 'rwp', 'kind', 'reference'),
        ('quantities', 'n_free', 'value', 51.0),
        ('quantities', 'reduced_chi_square', 'value', 4.0),
        ('quantities', 'rwp', 'tol_rel', 0.05),
    ]
    for block, name, field, value in changes:
        bad = copy.deepcopy(expected)
        bad[block][name][field] = value
        with pytest.raises(AssertionError):
            assert_cli_expectations(FREE_WAVELENGTH_CASE, bad)
    held = expected['variants']['wavelength-held']['quantities']
    for name, field, value in [('rwp', 'value', 1.0), ('n_free', 'kind', 'regression-pin')]:
        original, held[name][field] = held[name][field], value
        with pytest.raises(AssertionError):
            assert_cli_expectations(FREE_WAVELENGTH_CASE, expected)
        held[name][field] = original
    del expected['variants']['wavelength-held']
    with pytest.raises(AssertionError, match='a fit that holds it'):
        assert_cli_expectations(FREE_WAVELENGTH_CASE, expected)


@pytest.mark.parametrize(
    'escape',
    [
        'missing-variant',
        'empty-shared',
        'missing-one-shared',
        'extra-shared',
        'relabelled-shared',
        'changed-shared-value',
        'unbounded-shared',
        'wrong-off-free-count',
        'relabelled-off-free-count',
        'changed-full-rwp',
        'relaxed-full-rwp',
        'relabelled-full-rwp',
        'missing-scan-template',
        'ordinary-case-moved-to-variant',
    ],
)
def test_comparison_contract_refuses_missing_or_relabelled_references(escape):  # noqa: PLR0912 - explicit record mutations
    case = 'pd-neut-cwl_hs-hrpt'
    if escape == 'missing-scan-template':
        case = 'pd-xray-cwl_latp-bm01_scan'
    elif escape == 'ordinary-case-moved-to-variant':
        case = 'pd-neut-cwl_lbco-hrpt'
    path = CLI / case / 'expected.json'
    expected = json.loads(path.read_text())
    assert_cli_expectations(case, expected)
    bad = copy.deepcopy(expected)
    if escape == 'ordinary-case-moved-to-variant':
        bad['variants'] = {'asymmetry-off': {'quantities': bad['quantities']}}
    elif escape == 'missing-scan-template':
        del bad['template']
    else:
        values = bad['variants']['asymmetry-off']['quantities']
        shared = [name for name in values if name.startswith('param.')]
        if escape == 'missing-variant':
            del bad['variants']['asymmetry-off']
        elif escape == 'empty-shared':
            for name in shared:
                del values[name]
        elif escape == 'missing-one-shared':
            del values[shared[0]]
        elif escape == 'extra-shared':
            values['param.unknown.value'] = copy.deepcopy(values[shared[0]])
        elif escape == 'relabelled-shared':
            values[shared[0]]['kind'] = 'regression-pin'
        elif escape == 'changed-shared-value':
            values[shared[0]]['value'] += 1
        elif escape == 'unbounded-shared':
            values[shared[0]]['tol_abs'] = float('inf')
        elif escape == 'wrong-off-free-count':
            values['n_free']['value'] += 1
        elif escape == 'relabelled-off-free-count':
            values['n_free']['kind'] = 'regression-pin'
        elif escape == 'changed-full-rwp':
            bad['quantities']['rwp']['value'] += 1
        elif escape == 'relaxed-full-rwp':
            for field, value in [('tol_rel', 0.5), ('tol_abs', 1.0)]:
                relaxed = copy.deepcopy(expected)
                relaxed['quantities']['rwp'][field] = value
                with pytest.raises(AssertionError):
                    assert_cli_expectations(case, relaxed)
            return
        elif escape == 'relabelled-full-rwp':
            bad['quantities']['rwp']['kind'] = 'regression-pin'
    with pytest.raises(AssertionError):
        assert_cli_expectations(case, bad)


@pytest.mark.parametrize(
    'escape',
    [
        'unlabelled-cell',
        'missing-cell',
        'extra-cell',
        'relaxed-cell-pin',
        'relabelled-latp-phase',
        'changed-latp-reference',
        'relaxed-latp-bound',
        'relaxed-other-case-bound',
        'unlabelled-other-case-value',
        'other-case-pin',
        'wrong-status',
        'missing-status',
        'other-case-max-iter',
        'default-model-pin',
        'wrong-default-status',
        'wrong-provenance-link',
        'missing-resume-explanation',
    ],
)
def test_latp_minor_phase_disposition_cannot_escape_its_case_and_bounds(escape):  # noqa: PLR0912, PLR0915 - explicit disposition escapes
    case = 'pd-neut-cwl_hs-hrpt' if 'other-case' in escape else LATP_CASE
    path = CLI / case / 'expected.json'
    expected = json.loads(path.read_text())
    assert_cli_expectations(case, expected)
    bad = copy.deepcopy(expected)
    alternate = bad['variants']['asymmetry-off']
    values = alternate['quantities']
    cell = min(LATP_CELL_PINS)
    reference_name = 'param.latp.P1.fract_x.value'
    if escape == 'unlabelled-cell':
        for name in sorted(LATP_REGRESSION_PINS):
            unlabelled = copy.deepcopy(expected)
            del unlabelled['variants']['asymmetry-off']['quantities'][name]['kind']
            with pytest.raises(AssertionError):
                assert_cli_expectations(case, unlabelled)
        return
    if escape == 'missing-cell':
        del values[cell]
    elif escape == 'extra-cell':
        values['param.alpo4_c2221.cell_angle_alpha.value'] = copy.deepcopy(values[cell])
    elif escape == 'relaxed-cell-pin':
        values[cell]['tol_abs'] = 2 * COMPARISON_BOUNDS[case]['asymmetry-off'][cell]['tol_abs']
    elif escape == 'relabelled-latp-phase':
        values[reference_name]['kind'] = 'regression-pin'
    elif escape == 'changed-latp-reference':
        values[reference_name]['value'] += 1
    elif escape == 'relaxed-latp-bound':
        for name in [key for key in values if key.startswith('param.latp.')]:
            relaxed = copy.deepcopy(expected)
            relaxed['variants']['asymmetry-off']['quantities'][name]['tol_abs'] *= 1.01
            with pytest.raises(AssertionError):
                assert_cli_expectations(case, relaxed)
        return
    elif escape in {'relaxed-other-case-bound', 'unlabelled-other-case-value', 'other-case-pin'}:
        name = next(key for key in values if key.startswith('param.'))
        if escape == 'relaxed-other-case-bound':
            values[name]['tol_abs'] *= 1.01
        elif escape == 'unlabelled-other-case-value':
            del values[name]['kind']
        else:
            values[name]['kind'] = 'regression-pin'
    elif escape == 'wrong-status':
        alternate['status'] = 'max_iter'
    elif escape == 'missing-status':
        del alternate['status']
    elif escape == 'other-case-max-iter':
        alternate['status'] = 'max_iter'
    elif escape == 'default-model-pin':
        bad['quantities'][cell] = copy.deepcopy(values[cell])
    elif escape == 'wrong-default-status':
        bad['status'] = 'max_iter'
    elif escape == 'wrong-provenance-link':
        bad['source']['provenance'] = 'README.md'
    elif escape == 'missing-resume-explanation':
        reason = (CLI / LATP_CASE / 'PROVENANCE.md').read_text()
        for missing in [
            reason.replace('two resumed', 'three resumed'),
            reason.replace('max_iter', 'done'),
            reason.replace('now converges', 'does not converge'),
            reason.replace('expected status is `done`', 'expected status is `max_iter`'),
            reason.replace('4643af79', 'unrecorded'),
            'AlPO4 cells; FullProf lower minimum; regression pins; crysta; max_iter',
        ]:
            with pytest.raises(AssertionError):
                assert_latp_provenance(missing)
        return
    with pytest.raises(AssertionError):
        assert_cli_expectations(case, bad)
