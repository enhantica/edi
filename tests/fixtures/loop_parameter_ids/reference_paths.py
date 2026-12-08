"""Read each immutable reference input once and map engine labels to declared row IDs."""

import re

from tests.fixtures.loop_parameter_ids.historical_fit_ids import _loops  # noqa: PLC2701

TOF_INSTRUMENT_FIELDS = (
    'rise_alpha_0',
    'rise_alpha_1',
    'decay_beta_0',
    'decay_beta_1',
    'broad_gauss_sigma_0',
    'broad_gauss_sigma_1',
    'broad_gauss_sigma_2',
    'broad_lorentz_gamma_0',
    'broad_lorentz_gamma_1',
    'broad_lorentz_gamma_2',
)
TOF_PHASE_FIELDS = {
    'broad_gauss_size': 'size_gauss',
    'broad_gauss_strain': 'strain_gauss',
    'broad_lorentz_size': 'size_lorentz',
    'broad_lorentz_strain': 'strain_lorentz',
}


def reference_paths(project):
    result = {}
    for path in sorted((project / 'experiments').glob('*.edi')):
        loops = list(_loops(path.read_bytes()))
        backgrounds = [
            row for tags, rows in loops if '_background.position' in tags for row in rows
        ]
        links = [
            row for tags, rows in loops if '_linked_structure.structure_id' in tags for row in rows
        ]
        assert len(links) == 1, 'Each frozen scale label must reach exactly one declared structure'
        result[path.stem] = {
            'background': [
                row.get('_background.id', str(i + 1)) for i, row in enumerate(backgrounds)
            ],
            'structure': links[0]['_linked_structure.structure_id'],
        }
    return result


def joint_fit_path(label, reference):
    """Translate a frozen single-phase WISH label into an owned joint-result path."""
    owner, _, field = label.partition('.')
    if owner in reference:
        bank = reference[owner]
        aliases = {
            'calib_d_to_tof_offset': 'instrument.calib_d_to_tof_offset',
            'calib_d_to_tof_linear': 'instrument.calib_d_to_tof_linear',
            'calib_d_to_tof_quadratic': 'instrument.calib_d_to_tof_quadratic',
            'scale': f'linked_structures[{bank["structure"]}].scale',
            'abscor1': 'absorption.abscor1',
        }
        background = re.fullmatch(r'background\[(\d+)\]', field)
        profile_field = field.removeprefix('peak.')
        if background is not None:
            key = bank['background'][int(background.group(1))]
            path = f'background[{key}].intensity'
        elif field in aliases:
            path = aliases[field]
        elif profile_field in TOF_PHASE_FIELDS:
            path = f'microstructure[{bank["structure"]}].{TOF_PHASE_FIELDS[profile_field]}'
        else:
            assert profile_field in TOF_INSTRUMENT_FIELDS, (
                f'Every frozen joint profile field must have a declared owner: {label!r}'
            )
            path = f'instrument_profile.{profile_field}'
        return f'experiments[{owner}].{path}'
    if label == 'cell_length_a':
        return 'structure.cell.length_a'
    assert field in {'fract_x', 'fract_y', 'fract_z', 'adp_iso', 'occupancy'}, (
        f'Every frozen joint structural label must have a declared owner: {label!r}'
    )
    return f'structure.atom_sites[{owner}].{field}'
