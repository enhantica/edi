"""Saved projects keep their scientific problem when names migrate."""

import json
import re
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.cif_import_baseline.generate_readers import saved_columns
from tests.fixtures.project_save.reference import declared_rule
from tests.fixtures.saved_spelling.fit_state import assert_written_parameters, parameter_state
from tools.testing.fit_policy import generated_project

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/profile_schema_history'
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


def _check_model(project, reference):
    expected = [[_identity(name), *values] for name, *values in reference['parameters']]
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


@pytest.mark.parametrize('name', GENERATOR['VERSIONS'])
def test_saved_profile_schema_preserves_values_fit_and_rewrites_names(tmp_path, name):
    source, expected = _stage(tmp_path, name)
    settings = _historical_profile_settings(source)
    project = edi.Project.load(source)
    assert (
        sorted(experiment.name for experiment in project.experiments) == expected['experiments']
    ), 'Migration must preserve every original bank'
    _check_profile_settings(project, settings)
    _check_model(project, expected)
    rule = declared_rule(source)
    assert project.su_rule == rule, 'The loaded project uses the archived or default IUCr rule'
    before_save = parameter_state(project)
    saved = tmp_path / 'saved'
    project.save_as(saved)
    _check_save(saved, settings)
    reopened = edi.Project.load(saved)
    _check_profile_settings(reopened, settings)
    assert_written_parameters(reopened, before_save, rule=rule, round_plain=True)
    assert GENERATOR['relation_state'](reopened) == GENERATOR['relation_state'](project), (
        'The schema-six reopen must preserve all migrated aliases and constraints'
    )
    # Save applies written precision to the live model. Replay the archived fit at
    # its original precision through an independently loaded project.
    project = edi.Project.load(source)
    _check_model(project, expected)
    with np.load(FIXTURE / 'profiles.npz', allow_pickle=False) as profiles:
        project.analysis.calculate()
        _check_pattern(project, profiles, name)
        outcome = project.analysis.fit()
        target = expected['fit']
        assert outcome.converged == target['converged'], (
            'Migration must preserve the historical fit termination'
        )
        values = {_identity(key): value for key, value in target['values'].items()}
        assert outcome.values == pytest.approx(values, rel=1e-10, abs=1e-12), (
            'Migration must preserve every fitted value under its current name'
        )
        assert outcome.reduced_chi_square == pytest.approx(
            target['reduced_chi_square'], rel=1e-10, abs=1e-12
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
