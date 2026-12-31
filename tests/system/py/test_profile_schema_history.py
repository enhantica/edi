"""Saved projects keep their scientific problem when names migrate."""

import json
import re
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.c11_t4_cw_selection.profile_names import CW_PROFILE_TAGS
from tests.fixtures.cif_import_baseline.generate_readers import saved_columns
from tests.fixtures.project_save.reference import declared_rule
from tests.fixtures.report_units.iucr_reference import rounded_record
from tests.fixtures.saved_spelling.fit_state import assert_written_parameters, parameter_state
from tools.testing.fit_policy import generated_project

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/profile_schema_history'
CW_FIXTURE = FIXTURE.with_name('c11_t4_cw_selection')
GENERATOR = generated_project(FIXTURE / 'generate.py')
LEGACY_TERMS = {
    'broad_gauss_size': 'size_gauss',
    'broad_lorentz_size': 'size_lorentz',
    'broad_gauss_strain': 'strain_gauss',
    'broad_lorentz_strain': 'strain_lorentz',
    'asym_fcj_1': 'asym_fcj_sl',
    'asym_fcj_2': 'asym_fcj_dl',
    'ellipsoid_basis': 'size_ellipsoid_form',
    'axial_form': 'size_axial_form',
    'axis_h': 'size_index_h',
    'axis_k': 'size_index_k',
    'axis_l': 'size_index_l',
}
COMBINED_D20_VERSIONS = {'v2', 'v3', 'v4'}
D20_FIT_ENDPOINTS = {'v2', 'v3'}
D20_PHASE_WIDTHS = {
    'broad_lorentz_size': 'broad_lorentz_y',
    'broad_lorentz_strain': 'broad_lorentz_x',
}
D20_PHASE_WIDTH_ROW = {
    *D20_PHASE_WIDTHS,
    'broad_gauss_size',
    'broad_gauss_strain',
    'size_mixing',
    'strain_mixing',
}
PROFILE_TERMS = {'type': 'function', 'cutoff_fwhm': 'cutoff_widths'}
INSTRUMENT_TERMS = {
    'gauss_law': 'broad_gauss_law',
    'lorentz_law': 'broad_lorentz_law',
    'resolution_kind': 'kind',
}
OBSOLETE = re.compile(
    r'(?:^|[.])_?peak(?:_table)?\.[a-z_]|'
    r'_microstructure\.(?:broad_(?:gauss|lorentz)_(?:size|strain)|'
    r'axis_[hkl]|axial_form|ellipsoid_basis)\b|'
    r'_microstructure_(?:size|strain)_coefficient\.label\b',
    re.IGNORECASE,
)


def _member(name):
    if name.startswith('asym_beba_'):
        return name.replace('asym_beba_', 'asym_bb_', 1)
    if re.match(r'(?:rise|decay)_(?:thermal|epithermal)_', name):
        return name.replace('_', '_time_', 1)
    return LEGACY_TERMS.get(name, name)


def _identity(old):
    before, seam, member = old.rpartition('.peak.')
    if seam:
        if member in PROFILE_TERMS or member.startswith('mixing_eta_'):
            return before + '.peak_profile.' + PROFILE_TERMS.get(member, member)
        return before + '.instrument_profile.' + INSTRUMENT_TERMS.get(member, _member(member))
    if '.' in old:
        owner, member = old.rsplit('.', 1)
        return owner + '.' + _member(member)
    return _member(old)


def _stage(tmp_path, name):
    root = tmp_path / name
    files = GENERATOR['project_files'](name)
    reference = json.loads((FIXTURE / 'reference.json').read_text())['projects'][name]
    assert GENERATOR['input_digests'](files) == reference['inputs'], (
        'The migration vehicle must be the byte-exact saved historical project'
    )
    for relative, data in files.items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    for path in (root / 'experiments').glob('*.edi'):
        block = gemmi.cif.read_file(str(path)).sole_block()
        assert block.find_value('_edi.schema_version') == name[1:], (
            'Each historical instrument file must carry the declared source version'
        )
    return root, reference


def _historical_profile_settings(root):
    settings = {}
    for experiment in (root / 'experiments').glob('*.edi'):
        block = gemmi.cif.read_file(str(experiment)).sole_block()
        function = block.find_value('_peak.type').replace('-', '_')
        cutoff = gemmi.cif.as_number(block.find_value('_peak.cutoff_fwhm'))
        settings[experiment.stem] = function, cutoff
    return settings


def _check_profile_settings(project, settings):
    for experiment in project.experiments:
        function, cutoff = settings[experiment.name]
        assert experiment.peak_profile.function == getattr(
            edi.PeakProfileTypeEnum, function.upper()
        ), f'{experiment.name}: loading must preserve the historical selector'
        assert experiment.peak_profile.cutoff_widths == cutoff, (
            f'{experiment.name}: loading must preserve the historical cutoff'
        )


def _check_save(path, settings):
    for name, (function, cutoff) in settings.items():
        experiment = path / 'experiments' / f'{name}.edi'
        columns = saved_columns(experiment.read_text())
        assert columns['_edi_schema_version'] == ['6'], (
            'Saving any older instrument must emit schema 6'
        )
        assert columns['_peak_profile_function'] == [function], (
            'The saved profile must carry the original function under its current selector'
        )
        assert [float(value) for value in columns['_peak_profile_cutoff_widths']] == [cutoff], (
            'The saved profile must carry the original cutoff under its current setting'
        )
    for file in path.rglob('*.edi'):
        for line in file.read_text().splitlines():
            text = line.strip()
            assert not OBSOLETE.search(text.replace(' ', '.')), (
                f'{file.name}: written tags and parameter references use current names'
            )


def _expected_parameters(reference, name, source):
    # The old capture used zero as its missing-uncertainty sentinel. These
    # archived inputs do not declare a numerical zero uncertainty.
    explicit_zero = re.compile(rb'[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?\(0+\)')
    assert all(not explicit_zero.search(path.read_bytes()) for path in source.rglob('*.edi')), (
        'The archived starts contain no explicit zero-uncertainty token'
    )
    parameters = [
        [
            member,
            value,
            None if su == 0 else su,
            free,
            constrained,
            start,
            None if start_su == 0 and start is None else start_su,
        ]
        for member, value, su, free, constrained, start, start_su in reference['parameters']
    ]
    if name not in COMBINED_D20_VERSIONS:
        return [[_identity(member), *values] for member, *values in parameters]

    # The archived capture moved X/Y into the one D20 phase row. Project the same
    # state back onto the instrument coordinates of the original unsplit bank.
    instrument_widths = {
        D20_PHASE_WIDTHS[member]: values
        for member, *values in parameters
        if member in D20_PHASE_WIDTHS
    }
    expected = []
    for member, *values in parameters:
        if member in D20_PHASE_WIDTH_ROW:
            continue
        expected.append([_identity(member), *instrument_widths.get(member, values)])
        if member == 'calib_twotheta_offset':
            # ADR-0129 also lists the two undeclared CW shifts as fixed zero.
            expected.extend([
                ['calib_sample_displacement', 0.0, None, False, False, None, None],
                ['calib_sample_transparency', 0.0, None, False, False, None, None],
            ])
    return expected


def _fit_identity(key, name):
    owner, _, member = key.rpartition('.')
    if (
        name in COMBINED_D20_VERSIONS
        and owner == 'experiment.microstructure[cosio]'
        and member in D20_PHASE_WIDTHS
    ):
        return f'experiment.instrument_profile.{D20_PHASE_WIDTHS[member]}'
    return _identity(key)


def _check_combined_d20(project, name):
    if name not in COMBINED_D20_VERSIONS:
        return
    assert project.experiment.peak_profile.width_model == 'combined', (
        'An unmarked legacy D20 bank defaults to Combined'
    )
    assert not list(project.experiment.microstructure), (
        'The unsplit D20 bank has no phase-owned widths'
    )


def _check_model(project, reference, name, source):
    expected = _expected_parameters(reference, name, source)
    assert GENERATOR['model_values'](project) == expected, (
        'Migration must retain every parameter value, uncertainty, freedom and starting value'
    )
    relations = reference['relations']
    assert GENERATOR['relation_state'](project) == {
        'aliases': {key: _identity(value) for key, value in relations['aliases'].items()},
        'constraints': relations['constraints'],
    }, 'Migration must retain the aliases and constraints with current parameter identities'


def _check_pattern(project, profiles, name, *, fit=False):
    for experiment in project.experiments:
        axis, measured, su, calculated = GENERATOR['observations'](experiment)
        prefix = f'{name}/{experiment.name}/'
        for column, actual in (('axis', axis), ('meas', measured), ('su', su)):
            np.testing.assert_array_equal(
                actual,
                profiles[prefix + column],
                err_msg=f'Migration must retain all original {experiment.name} {column} entries',
            )
        target = profiles[prefix + ('fit' if fit else 'calculated')]
        np.testing.assert_allclose(
            calculated,
            target,
            rtol=1e-10,
            atol=1e-12,
            err_msg=f'Migration must retain the complete {experiment.name} regression profile',
        )


def _check_explicit_separate_pattern(tmp_path, profiles):
    source, _ = _stage(tmp_path / 'separate', 'v4')
    bank = source / 'experiments/d20.edi'
    bank.write_text(bank.read_text() + '\n_peak_profile.width_model separate\n')
    project = edi.Project.load(source)
    project.analysis.calculate()
    _check_pattern(project, profiles, 'v4')


def _check_fit_values(name, outcome, target):
    values = {_fit_identity(key, name): value for key, value in target['values'].items()}
    assert outcome.values.keys() == values.keys(), (
        'Migration must retain exactly the fitted parameter identities'
    )
    if name not in D20_FIT_ENDPOINTS:
        assert outcome.values == pytest.approx(values, rel=1e-10, abs=1e-12), (
            'Migration must preserve every fitted value under its current name'
        )
        return

    uncertainty = target['uncertainty']
    assert uncertainty.keys() == values.keys(), (
        'The D20 fit reference gives an uncertainty for every fitted identity'
    )
    for key, expected in values.items():
        su = uncertainty[key]
        assert np.isfinite(su) and su > 0, f'{key}: the recorded D20 uncertainty is positive'
        assert outcome.values[key] == pytest.approx(expected, rel=0, abs=su), (
            f'{key}: migration keeps the D20 fit within its recorded standard uncertainty'
        )


def _expected_reduced_chi_square(name, profiles, target):
    if name != 'v5' and name not in D20_FIT_ENDPOINTS:
        return target['reduced_chi_square']
    # ADR-0124 defines the objective as weighted residuals per degree of freedom.
    bank = 'dream' if name == 'v5' else 'd20'
    prefix = f'{name}/{bank}/'
    fitted = profiles[prefix + 'fit']
    used = np.isfinite(fitted)
    points = np.count_nonzero(used)
    nfree = len(target['values'])
    if name == 'v5':
        assert points == 1948 and nfree == 1, (
            'The archived DREAM fit has 1948 weighted observations and one free scale'
        )
    else:
        assert points == target['observations_used'], (
            f'{name}: the archived D20 endpoint must retain its weighted observations'
        )
    observed = profiles[prefix + 'meas'][used]
    sigma = profiles[prefix + 'su'][used]
    return np.sum(((observed - fitted[used]) / sigma) ** 2) / (points - nfree)


@pytest.mark.parametrize('name', GENERATOR['VERSIONS'])
def test_saved_profile_schema_preserves_values_fit_and_rewrites_names(tmp_path, name):
    source, expected = _stage(tmp_path, name)
    settings = _historical_profile_settings(source)
    project = edi.Project.load(source)
    assert (
        sorted(experiment.name for experiment in project.experiments) == expected['experiments']
    ), 'Migration must preserve every original bank'
    _check_profile_settings(project, settings)
    _check_model(project, expected, name, source)
    _check_combined_d20(project, name)
    rule = declared_rule(source)
    assert project.su_rule == rule, 'The loaded project uses the archived or default IUCr rule'
    before_save = parameter_state(project)
    saved = tmp_path / 'saved'
    project.save_as(saved)
    _check_save(saved, settings)
    reopened = edi.Project.load(saved)
    _check_profile_settings(reopened, settings)
    _check_combined_d20(reopened, name)
    if name in COMBINED_D20_VERSIONS:
        block = gemmi.cif.read_file(str(saved / 'experiments/d20.edi')).sole_block()
        assert all(
            block.find_value(f'_instrument_profile.{member}')
            for member in D20_PHASE_WIDTHS.values()
        ), 'The saved D20 widths retain their instrument identities'
        assert not list(block.find_values('_microstructure.structure_id')), (
            'The saved D20 bank does not introduce a phase width identity'
        )
    assert_written_parameters(reopened, before_save, rule=rule)
    assert GENERATOR['relation_state'](reopened) == GENERATOR['relation_state'](project), (
        'The schema-six reopen must preserve all migrated aliases and constraints'
    )
    # Save applies written precision to the live model. Replay the archived fit at
    # its original precision through an independently loaded project.
    project = edi.Project.load(source)
    _check_model(project, expected, name, source)
    with np.load(FIXTURE / 'profiles.npz', allow_pickle=False) as profiles:
        project.analysis.calculate()
        _check_pattern(project, profiles, name)
        if name == 'v4':
            _check_explicit_separate_pattern(tmp_path, profiles)
        outcome = project.analysis.fit()
        target = expected['fit']
        assert outcome.converged == target['converged'], (
            'Migration must preserve the historical fit termination'
        )
        _check_fit_values(name, outcome, target)
        assert outcome.reduced_chi_square == pytest.approx(
            _expected_reduced_chi_square(name, profiles, target), rel=1e-10, abs=1e-12
        ), 'Migration must preserve the least-squares objective'
        _check_pattern(project, profiles, name, fit=True)


def _check_stale_refusal(refusal, stale):
    assert stale in str(refusal), 'Schema six may refuse the stale item by its exact name'


def test_current_save_never_writes_hand_inserted_old_profile_items(tmp_path):
    source, _reference = _stage(tmp_path, 'v3')
    settings = _historical_profile_settings(source)
    current = tmp_path / 'current'
    original = edi.Project.load(source)
    original.save_as(current)
    _check_save(current, settings)
    path = current / 'experiments/d20.edi'
    saved_values = GENERATOR['model_values'](edi.Project.load(current))
    current_text = path.read_text()
    for stale, payload in (
        ('_peak.broad_gauss_u', '9876543'),
        ('_peak.type', 'cwl-gaussian'),
        ('_peak.cutoff_fwhm', '1'),
        ('_peak.asym_fcj_1', '0.973'),
    ):
        path.write_text(current_text + f'\n{stale} {payload}\n')
        try:
            reloaded = edi.Project.load(current)
        except edi.ValidationError as refusal:
            _check_stale_refusal(refusal, stale)
            continue
        assert GENERATOR['model_values'](reloaded) == saved_values, (
            f'An obsolete handwritten {stale} must leave every current parameter unchanged'
        )
        again = tmp_path / 'again'
        reloaded.save_as(again)
        _check_save(again, settings)


@pytest.mark.parametrize('alias', ['_pd_calib.2theta_offset', '_instr.2theta_offset'])
def test_foreign_cif_profile_calibration_alias_retains_its_value(alias):
    cif = f"""\
data_external_calibration
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_easydiffraction_peak.type cwl-gaussian
_easydiffraction_peak.cutoff_fwhm 5
_easydiffraction_peak.broad_gauss_u 0.0834
_easydiffraction_peak.broad_gauss_v 0
_easydiffraction_peak.broad_gauss_w 0.15
_instr.wavelength 1.494
{alias} 0.6225
"""
    experiment = edi.ExperimentFactory.from_cif_str(cif)
    assert experiment.instrument.setup_wavelength.value == pytest.approx(1.494), (
        'The foreign instrument wavelength alias must still load its authored wavelength'
    )
    assert experiment.instrument.calib_twotheta_offset.value == pytest.approx(0.6225), (
        'Both foreign offset spellings must still load their authored nonzero calibration'
    )


def test_legacy_cwl_round_trip_preserves_combined_and_separate_widths(tmp_path):
    for mode in ('combined', 'separate'):
        _round_trip_cw_widths(tmp_path / mode, mode)


def _round_trip_cw_widths(tmp_path: Path, mode: str) -> None:
    source = tmp_path / 'source'
    experiment_path = Path('experiments/wish_5_6.edi')
    bank = source / experiment_path
    bank.parent.mkdir(parents=True)
    structure = source / 'structures/ncaf.edi'
    structure.parent.mkdir()
    structure.write_bytes((CW_FIXTURE / 'structure.edi').read_bytes())
    parameters = (CW_FIXTURE / 'cases/cwl_valid.edi').read_text(encoding='utf-8')
    replacements = {
        '_peak.broad_lorentz_x 0\n': '_peak.broad_lorentz_x 0.031\n',
        '_peak.broad_lorentz_y 0.054515\n': '_peak.broad_lorentz_y 0.05451(12)\n',
    }
    if mode == 'separate':
        replacements['_peak.cutoff_fwhm 12\n'] = (
            '_peak.cutoff_fwhm 12\n_peak_profile.width_model separate\n'
        )
    for old, new in replacements.items():
        assert parameters.count(old) == 1, 'The fixture must have one legacy input cell per tag'
        parameters = parameters.replace(old, new)
    bank.write_text(parameters, encoding='utf-8')

    project = edi.Project.load(source)
    _assert_loaded_cw_widths(project.experiment, mode)
    destination = tmp_path / 'round-trip-destination'
    project.save_as(destination)
    experiment_text = (destination / experiment_path).read_text(encoding='utf-8')
    assert '_experiment_type.beam_mode "constant wavelength"\n' in experiment_text, (
        'The canonical save must retain the quoted constant-wavelength selector'
    )
    _assert_written_cw_profile(
        parameters,
        experiment_text,
        project.experiment.linked_structure.structure_id,
        mode,
    )
    reopened = edi.Project.load(destination)
    _assert_loaded_cw_widths(reopened.experiment, mode)


def _assert_loaded_cw_widths(experiment, mode):
    assert experiment.peak_profile.width_model == mode, (
        'The default is Combined and the explicit Separate token selects phase widths'
    )
    profile = experiment.instrument_profile
    rows = list(experiment.microstructure)
    if mode == 'separate':
        assert len(rows) == 1, 'Separate migrates the legacy widths to the linked phase'
        assert (profile.broad_lorentz_x.value, profile.broad_lorentz_y.value) == (0, 0), (
            'Separate clears both migrated instrument coefficients'
        )
        x, y = rows[0].strain_lorentz, rows[0].size_lorentz
    else:
        assert not rows, 'Combined keeps the legacy widths without creating phase rows'
        x, y = profile.broad_lorentz_x, profile.broad_lorentz_y
    assert (x.value, x.free, x.uncertainty) == (0.031, False, None), (
        'The authored fixed X retains its value, freedom and absent uncertainty'
    )
    assert (y.value, y.free) == (0.05451, True), 'The authored Y retains its value and freedom'
    assert y.uncertainty == pytest.approx(0.00012), 'The authored Y retains its uncertainty'


def _assert_written_cw_profile(source_text, experiment_text, phase, mode):
    source_lines = source_text.splitlines()
    saved_lines = experiment_text.splitlines()
    source_cells = [line.split(maxsplit=1) for line in source_lines if line.strip()]
    saved_cells = [line.split(maxsplit=1) for line in saved_lines if line.strip()]
    source_widths = [pair for pair in source_cells if pair[0] in CW_PROFILE_TAGS]
    saved_widths = [pair for pair in saved_cells if pair[0] in CW_PROFILE_TAGS.values()]
    assert len(source_widths) == len(CW_PROFILE_TAGS) and {tag for tag, _ in source_widths} == set(
        CW_PROFILE_TAGS
    ), 'The pinned CW source must provide all seven unique historical cells'
    assert len(saved_widths) == len(CW_PROFILE_TAGS), 'The save must write seven unique bank cells'
    expected = {
        CW_PROFILE_TAGS[tag]: rounded_record(f'{tag} {value}'.encode(), 'iucr_99')
        .decode()
        .split(maxsplit=1)[1]
        for tag, value in source_widths
    }
    block = gemmi.cif.read_string(experiment_text).sole_block()
    x_tag = '_instrument_profile.broad_lorentz_x'
    y_tag = '_instrument_profile.broad_lorentz_y'
    if mode == 'separate':
        assert list(block.find_values('_microstructure.structure_id')) == [phase], (
            'Separate writes the migrated widths under the linked phase ID'
        )
        assert list(block.find_values('_microstructure.strain_lorentz')) == [expected[x_tag]], (
            'The saved phase strain retains the unchanged authored X token'
        )
        assert list(block.find_values('_microstructure.size_lorentz')) == [expected[y_tag]], (
            'The saved phase size retains the independently rounded Y token and uncertainty'
        )
        expected[x_tag] = expected[y_tag] = '0'
    else:
        assert not list(block.find_values('_microstructure.structure_id')), (
            'Combined saves both widths on the instrument without a microstructure loop'
        )
    assert dict(saved_widths) == expected, (
        'The saved bank keeps the exact mapped set, authored digits and IUCr uncertainties'
    )
