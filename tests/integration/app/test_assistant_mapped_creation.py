"""A project created from mapped values keeps each value, or names the first wrong part."""

import copy
import os
from pathlib import Path

import pytest

from tests.integration.app.test_assistant_misfit_workflow import replies
from tests.system.py import test_e11_t5_dev_native_integration as native

ROOT = Path(__file__).resolve().parents[3]

MAPPED = {
    'name': 'mapped_phase',
    'space_group': {'name_h_m': 'P 1', 'coord_system_code': ''},
    'cell': {
        'length_a': 6.173,
        'length_b': 5.917,
        'length_c': 4.863,
        'angle_alpha': 86.3,
        'angle_beta': 93.1,
        'angle_gamma': 112.7,
    },
    'atom_sites': [
        {
            'id': 'first_site',
            'type_symbol': 'Si',
            'fract_x': 0.173,
            'fract_y': 0.281,
            'fract_z': 0.419,
            'occupancy': 0.73,
        },
        {
            'id': 'second_site',
            'type_symbol': 'O',
            'fract_x': 0.611,
            'fract_y': 0.742,
            'fract_z': 0.853,
            'occupancy': 0.91,
        },
    ],
    # The other order than the sites: a row belongs to the site it names.
    'atom_site_adps': [
        {
            'id': 'second_site',
            'adp_type': 'Uani',
            'adp_11': 0.011,
            'adp_22': 0.013,
            'adp_33': 0.017,
            'adp_12': 0.001,
            'adp_13': 0.002,
            'adp_23': 0.003,
        },
        {'id': 'first_site', 'adp_type': 'Uiso', 'adp_iso': 0.0123},
    ],
}
RECIPE = {
    'project_name': 'mapped-creation',
    'description': 'Explicit synthetic values',
    'experiment_name': 'mapped_bank',
    'sample_form': 'powder',
    'beam_mode': 'constant wavelength',
    'radiation_probe': 'neutron',
    'scattering_type': 'bragg',
    'peak_profile': 'cwl_tch_pseudo_voigt',
    'wavelength': 1.237,
    'zero_offset': 0.013,
    'phase_scale': 1.1,
    'background': [
        {'position': 10, 'intensity': 167},
        {'position': 80.4, 'intensity': 140},
        {'position': 164.85, 'intensity': 109},
    ],
    'exclusions': [{'first': 10, 'second': 12.5}, {'first': 150, 'second': 164.85}],
    'initial_parameters': [],
}


@pytest.fixture
def actor(tmp_path):
    folder = tmp_path / 'actor'
    folder.mkdir()
    binary = Path(
        os.environ.get(
            'EDI_ASSISTANT_UI_PROBE',
            ROOT / 'build/app/assistant-ui-probe/assistant_real_owner_probe',
        )
    )
    started = native.MainActor(binary, folder, {'turns': [[]]}, False)
    try:
        yield started
    finally:
        started.close()


def create(actor, requests):
    """The reply to each creation request, by its name, asked for in one turn."""
    assert actor.command('create', name=RECIPE['project_name'])['reply']['created'], (
        'The requests start from an ordinary empty project'
    )
    data = ROOT / 'tests/fixtures/background_estimate/meas-lbco-hrpt.xye'
    token = actor.begin_current_file_selection()
    assert actor.command('selected_add', token=token, paths=[str(data)])['reply']['added'], (
        'The measured pattern is a selected file'
    )
    file_id = actor.last['ui']['selected_files'][0]['id']
    actor.configure_turns([
        [
            native.tool_call(
                'create_cwl_project',
                name,
                mapped_structure=mapped,
                data_file_id=file_id,
                recipe=recipe,
            )
            for name, mapped, recipe in requests
        ]
    ])
    actor.request('Construct this explicit manual setup and preserve supplied values.')
    actor.until(
        lambda row: len(actor.responses()) == len(requests) and row['ui']['state'] == 'idle'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    return replies(actor)


def other_sample(_mapped, recipe):
    recipe['sample_form'] = 'single crystal'


def no_wavelength(_mapped, recipe):
    recipe['wavelength'] = 0


def blank_name(mapped, _recipe):
    mapped['name'] = ''


def group_as_text(mapped, _recipe):
    mapped['space_group'] = 'P 1'


def length_as_text(mapped, _recipe):
    mapped['cell']['length_a'] = '6.173'


def no_sites(mapped, _recipe):
    mapped['atom_sites'] = []


def unknown_displacement(mapped, _recipe):
    mapped['atom_site_adps'][0]['adp_type'] = 'Uunknown'


def repeated_position(_mapped, recipe):
    recipe['background'][1]['position'] = 10


def reversed_exclusion(_mapped, recipe):
    recipe['exclusions'][0] = {'first': 12.5, 'second': 10}


# The parts in the order they are read: the recipe's own values, the mapped structure as the
# tool describes it (name, space group, cell, sites, displacements), then the pattern's rows.
FAULTS = [
    (other_sample, None, 'powder/CW/neutron/Bragg'),
    (no_wavelength, None, 'Supply actual wavelength'),
    (blank_name, 'invalid_text', ''),
    (group_as_text, 'object_required', ''),
    (length_as_text, 'finite_number_required', ''),
    (no_sites, 'minimum_items', ''),
    (unknown_displacement, 'missing_or_unsupported_fields', ''),
    (repeated_position, None, 'strictly increasing positions'),
    (reversed_exclusion, None, 'finite ordered pairs'),
]


def test_a_refused_creation_names_the_first_wrong_part(actor):
    requests = []
    for number, (fault, _, _) in enumerate(FAULTS):
        mapped, recipe = copy.deepcopy(MAPPED), copy.deepcopy(RECIPE)
        for apply, _, _ in FAULTS[number:]:
            apply(mapped, recipe)
        requests.append((fault.__name__, mapped, recipe))
    answers = create(actor, requests)
    for fault, reason, message in FAULTS:
        answer = answers[fault.__name__]
        value = answer['value']
        assert not answer['success'] and value['status'] == 'refused', (
            f'{fault.__name__}: a wrong part refuses the whole request'
        )
        assert value.get('refusal_reason') == reason and message in value['message'], (
            f'{fault.__name__}: the refusal is for this part, not for a later one: {value}'
        )
        assert value.get('refusal_field') == ('mapped_structure' if reason else None), (
            f'{fault.__name__}: only a fault of the mapped structure names it as the field'
        )
    project = actor.last['ui']['project']
    assert project['structures'] == 0 and project['backgrounds'] == [], (
        'A refused request leaves the empty project as it was'
    )


def test_values_that_the_symmetry_ties_must_agree_with_it(actor):
    # A cubic cell has a = b = c, and a site of symmetry m-3m has U11 = U22 = U33 and no
    # off-diagonal component, so the first two requests contradict their space group.
    cubic = copy.deepcopy(MAPPED)
    cubic['space_group']['name_h_m'] = 'P m -3 m'
    cubic['cell'] = {
        'length_a': 4.0,
        'length_b': 4.0,
        'length_c': 4.0,
        'angle_alpha': 90,
        'angle_beta': 90,
        'angle_gamma': 90,
    }
    cubic['atom_sites'] = [
        {**cubic['atom_sites'][0], 'fract_x': 0, 'fract_y': 0, 'fract_z': 0},
    ]
    cubic['atom_site_adps'] = [
        {
            'id': 'first_site',
            'adp_type': 'Uani',
            'adp_11': 0.01,
            'adp_22': 0.01,
            'adp_33': 0.01,
            'adp_12': 0,
            'adp_13': 0,
            'adp_23': 0,
        }
    ]
    other_length = copy.deepcopy(cubic)
    other_length['cell']['length_b'] = 4.1
    other_component = copy.deepcopy(cubic)
    other_component['atom_site_adps'][0]['adp_33'] = 0.02
    answers = create(
        actor,
        [
            ('other-length', other_length, RECIPE),
            ('other-component', other_component, RECIPE),
            ('agreeing', cubic, RECIPE),
        ],
    )
    for name in ('other-length', 'other-component'):
        value = answers[name]['value']
        assert not answers[name]['success'] and (
            value.get('refusal_reason') == 'dependent_target_mismatch'
        ), f'{name}: a value that the symmetry sets differently is refused: {value}'
    assert answers['agreeing']['success'], (
        f'The same structure with agreeing values is created: {answers["agreeing"]}'
    )


def test_a_created_project_holds_each_supplied_value(actor, tmp_path):
    answers = create(actor, [('supplied', MAPPED, RECIPE)])
    assert answers['supplied']['success'], answers['supplied']
    project = actor.last['ui']['project']
    held = {
        (row['category'], row['row_label'], row['field']): row['value']
        for row in project['parameters']
    }
    supplied = {('cell', '', name): value for name, value in MAPPED['cell'].items()}
    for site in MAPPED['atom_sites']:
        for name in ('fract_x', 'fract_y', 'fract_z', 'occupancy'):
            supplied['atom_site', site['id'], name] = site[name]
    tensor, isotropic = MAPPED['atom_site_adps']
    supplied['atom_site', 'first_site', 'adp_iso'] = isotropic['adp_iso']
    for name in ('adp_11', 'adp_22', 'adp_33', 'adp_12', 'adp_13', 'adp_23'):
        supplied['atom_site_aniso', 'second_site', name] = tensor[name]
    supplied['instrument', '', 'setup_wavelength'] = RECIPE['wavelength']
    supplied['instrument', '', 'calib_twotheta_offset'] = RECIPE['zero_offset']
    assert {key: held.get(key) for key in supplied} == pytest.approx(supplied, abs=1e-12), (
        'Every supplied number is at its own parameter'
    )
    # A point is named by its position rounded to whole degrees.
    points = [
        (row['id'], row['position'], row['intensity'])
        for row in project['backgrounds'][0]['points']
    ]
    assert points == [('10', 10, 167), ('80', 80.4, 140), ('165', 164.85, 109)], (
        'The background keeps the supplied points in their order'
    )
    destination = tmp_path / 'saved'
    assert actor.command('save_as', path=str(destination))['reply']['saved'], (
        'The created project is saved'
    )
    saved = (destination / 'experiments/mapped_bank.edi').read_text(encoding='utf-8')
    rows = saved.partition('_excluded_region.end\n')[2].splitlines()[:2]
    assert [list(map(float, row.split())) for row in rows] == [[1, 10, 12.5], [2, 150, 164.85]], (
        'The exclusions are numbered from 1 in their order'
    )
