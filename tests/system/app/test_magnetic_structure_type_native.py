"""Structure type and magnetic categories through rendered application controls."""

import os
import shutil
from unittest import mock

import pytest

from tests.fixtures.magnetic_pnma import reference
from tests.fixtures.magnetic_type.inputs import generate
from tests.fixtures.symmetry_mode_fitting import mode_parents, rotational
from tests.integration.app.native_actor import ROOT, NativeActor

WISH_CASE = 'n_magnetic_conversion_preserves_displacive_modes'
CASES = [
    'a_create_defaults_to_crystal',
    'b_magnetic_cif_selects_magnetic',
    'c_switch_to_magnetic_opens_the_parent_popup',
    'd_return_to_crystal_requires_confirmation',
    'e_bns_fields_are_linked_and_searchable',
    'f_setting_shows_the_nontrivial_transform',
    'g_crystal_system_is_read_only',
    'h_derived_symbols_are_read_only_on_extra',
    'i_parent_is_always_on_extra',
    'j_sites_show_the_published_wyckoff_positions_and_fit_freedom',
    'k_rotational_import_holds_signed_file_rows',
    'l_mixed_file_import_sets_families_and_analysis_controls',
    'm_magnetic_family_uses_analysis_and_one_undo',
    WISH_CASE,
    'n_mixed_modes_reopen_held_rotations',
    'o_parent_record_converts_all_families',
    'p_each_family_set_and_clear_has_one_undo',
    'q_invalid_family_selection_preserves_the_previous_edit',
    'r_no_modes_refuses_a_mixed_list_atomically',
    's_created_general_site_is_its_own_reference',
    't_structure_text_admits_saved_family_metadata',
    'u_text_family_inverse_retains_signed_amplitude',
    'v_text_resumes_held_reference_with_one_undo',
    'w_text_admits_fixed_cell_uncertainty_companions',
]
NATIVE_FILE = 'tst_magnetic_structure_type.qml'
NATIVE_SELECTORS = {
    f'test_magnetic_structure_controls[{case}]': 'MagneticStructureType::test_' + case
    for case in CASES
}


@pytest.fixture(scope='module')
def actor(request, tmp_path_factory):
    selected = [
        item.name
        for item in request.session.items
        if getattr(item, 'module', None) is request.module
    ]
    assert selected == [name for name in NATIVE_SELECTORS if name in selected], (
        'Magnetic structure actors preserve Qt function order in the shared native host'
    )
    inputs = generate(tmp_path_factory.mktemp('magnetic-types'))
    rotational.project(inputs / 'rotational-only', 'rotational-only')
    measured = (reference.ROOT / 'experiment.edi').read_text()
    prefix, profile = measured.split('_data.intensity_meas_su\n', 1)
    # Keep the sample measured while reducing calculation and rendering work.
    sampled = prefix + '_data.intensity_meas_su\n' + '\n'.join(profile.splitlines()[::8]) + '\n'
    for case in ('mixed', 'magnetic-only'):
        rotational.project(inputs / case, case, sampled)
    mode_parents.prepare(inputs, sampled)
    atom_based = reference.project(inputs / 'atom-based-cosio', show=False)
    (atom_based / 'experiments/d20.edi').unlink()
    # Text Apply needs the independent structure and reference without a powder calculation.
    shutil.copytree(
        inputs / 'parent-record',
        inputs / 'text-parent-record',
        ignore=shutil.ignore_patterns('d20.edi'),
    )
    if f'test_magnetic_structure_controls[{WISH_CASE}]' in selected:
        wish = ROOT / 'tests/fixtures/projects/pd-neut-tof_ho2bacuo5-wish/project'
        shutil.copytree(wish, inputs / 'wish')
    with mock.patch.dict(os.environ, {'EDI_ACCEPTANCE_REFERENCE': str(inputs)}):
        native = NativeActor(
            tmp_path_factory.mktemp('magnetic-type-owner'),
            NATIVE_FILE,
            [NATIVE_SELECTORS[name] for name in selected],
            timeout=60,
        )
        try:
            yield native
        finally:
            native.close()


@pytest.mark.parametrize('case', CASES)
def test_magnetic_structure_controls(case, actor):
    actor.run('MagneticStructureType::test_' + case)
