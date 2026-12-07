"""Structure type and magnetic categories through rendered application controls."""

import os
from unittest import mock

import pytest

from tests.fixtures.magnetic_pnma import reference
from tests.fixtures.magnetic_type.inputs import generate
from tests.fixtures.symmetry_mode_fitting import rotational
from tests.integration.app.native_actor import NativeActor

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
    'k_rotational_import_uses_atom_type_and_read_only_rows',
    'l_mixed_modes_use_per_family_controls',
    'm_magnetic_modes_use_analysis_and_conversion_controls',
    'n_mixed_modes_reopen_held_rotations',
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
    # The ISODISTORT Gamma capture uses the Pnma parent in the identity basis.
    mixed = inputs / 'mixed/structures/cosio.edi'
    mixed.write_text(
        mixed.read_text() + "\n_parent_space_group.name_H-M_alt 'Pnma'\n"
        '_parent_space_group.IT_number 62\n'
        "_parent_space_group.child_transform_Pp_abc 'a,b,c;0,0,0'\n"
        'loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n1 0,0,0\n'
    )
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
