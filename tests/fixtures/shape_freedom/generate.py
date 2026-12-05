"""Small input projects and symmetry expectations for crystallite-shape fitting."""

from pathlib import Path

# International Tables A table 3.1.2.1, with the two hexagonal settings of -3m.
# The twofold and threefold axes are stated in the hexagonal or unique-axis setting.
CELLS = {
    'triclinic': ('P -1', 2, '', (4.4, 5.2, 6.7, 77, 97, 105)),
    'monoclinic-a': ('P 2/m 1 1', 10, 'a1', (4.4, 5.2, 6.7, 101, 90, 90)),
    'monoclinic-b': ('P 1 2/m 1', 10, 'b1', (4.4, 5.2, 6.7, 90, 101, 90)),
    'monoclinic-c': ('P 1 1 2/m', 10, 'c1', (4.4, 5.2, 6.7, 90, 90, 101)),
    'orthorhombic': ('P m m m', 47, '', (4.4, 5.2, 6.7, 90, 90, 90)),
    'tetragonal-4m': ('P 4/m', 83, '', (4.4, 4.4, 6.7, 90, 90, 90)),
    'tetragonal-4mmm': ('P 4/m m m', 123, '', (4.4, 4.4, 6.7, 90, 90, 90)),
    'trigonal-3': ('P -3', 147, '', (4.4, 4.4, 6.7, 90, 90, 120)),
    'trigonal-3m1': ('P -3 m 1', 164, '', (4.4, 4.4, 6.7, 90, 90, 120)),
    'trigonal-31m': ('P -3 1 m', 162, '', (4.4, 4.4, 6.7, 90, 90, 120)),
    'trigonal-3-r': ('R -3', 148, 'r', (4.4, 4.4, 4.4, 81, 81, 81)),
    'trigonal-3m-r': ('R -3 m', 166, 'r', (4.4, 4.4, 4.4, 81, 81, 81)),
    'hexagonal-6m': ('P 6/m', 175, '', (4.4, 4.4, 6.7, 90, 90, 120)),
    'hexagonal-6mmm': ('P 6/m m m', 191, '', (4.4, 4.4, 6.7, 90, 90, 120)),
    'cubic-m3': ('P m -3', 200, '', (4.4, 4.4, 4.4, 90, 90, 90)),
    'cubic-m3m': ('P m -3 m', 221, '', (4.4, 4.4, 4.4, 90, 90, 90)),
}

SHAPES = ('ellipsoid', 'cylinder', 'prism')
VALUES = {
    'length_1': 11,
    'length_2': 16,
    'length_3': 23,
    'angle_1': 17,
    'angle_2': 29,
    'angle_3': 41,
    'size_tau': 1.16,
}
TERMS = frozenset(VALUES)


def fields(setting, shape):
    """Apply the axis permutations and the rotations that leave the body unchanged."""
    if setting.startswith('cubic'):
        return () if shape == 'cylinder' else ('length_1', 'size_tau')
    in_plane = ('length_1', 'length_3')
    if setting.startswith(('trigonal', 'tetragonal', 'hexagonal')):
        return (*in_plane, 'size_tau')
    if shape == 'cylinder':
        # The last Euler rotation is a spin around the cylinder's own axis.
        tilt = ('angle_1', 'angle_2') if setting == 'triclinic' else ()
        return (*in_plane, *tilt, 'size_tau')
    dimensions = ('length_1', 'length_2', 'length_3')
    if setting == 'triclinic':
        return (*dimensions, 'angle_1', 'angle_2', 'angle_3', 'size_tau')
    rotation = ('angle_1',) if setting.startswith('monoclinic') else ()
    return (*dimensions, *rotation, 'size_tau')


def _structure(setting):
    symbol, number, setting_code, cell = CELLS[setting]
    names = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    cell_text = ''.join(f'_cell.{key} {value}\n' for key, value in zip(names, cell, strict=True))
    space_group = f"_space_group.name_h_m '{symbol}'\n_space_group.it_number {number}\n"
    if setting_code:
        space_group += f'_space_group.coord_system_code {setting_code}\n'
    return (
        'data_phase\n_edi.schema_version 3\n'
        + cell_text
        + space_group
        + 'loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n'
        '_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.occupancy\n'
        '_atom_site.adp_iso\n_atom_site.adp_type\n_atom_site.wyckoff_letter\n'
        '_atom_site.multiplicity\nSi Si 0 0 0 1 0.3 Biso a 1\n'
    )


def _experiment(shape, freedom, *, switch):
    experiment = """\
data_pattern
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_calculator.type crysta
_scattering_source.xray_dispersion none
_instrument.setup_wavelength 1.54056
_instrument.setup_polarization_coefficient 0.5
_instrument.setup_monochromator_twotheta 0
_peak.type cwl-tch-pseudo-voigt
_peak.broad_gauss_u 0.01
_peak.broad_gauss_v 0
_peak.broad_gauss_w 0.01
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0
_peak.cutoff_fwhm 20
_absorption.type none
"""
    # Instrument and phase scale provide both fixed and free survivors of a shape switch.
    experiment += '_instrument.calib_twotheta_offset ' + ('0.01()' if switch else '0') + '\n'
    experiment += 'loop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 0.005\n'
    columns = {
        'structure_id': 'phase',
        'size_model': 'isotropic' if switch else 'shape',
        'strain_model': 'isotropic' if switch else 'none',
        'shape': shape,
        'shape_axis': 'c',
    }
    for key, value in VALUES.items():
        columns[key] = f'{value}()' if key in freedom else str(value)
    if switch:
        columns.update(broad_lorentz_size='0.25()', broad_lorentz_strain='0.01()')
    experiment += 'loop_\n' + ''.join(f'_sample_broadening.{key}\n' for key in columns)
    experiment += ' '.join(columns.values()) + '\n'
    experiment += (
        'loop_\n_data.two_theta\n_data.id\n_data.intensity_meas\n_data.intensity_meas_su\n'
    )
    return experiment + ''.join(
        f'{15 + index / 4:g} {index + 1} {100 + index % 17} 1\n' for index in range(361)
    )


def project_files(case_id):
    """Describe the exact starting files for a declared fit or app edit."""
    setting, shape, stage = case_id.split('--')
    if setting not in CELLS or shape not in SHAPES:
        raise ValueError(f'Unknown shape case {case_id!r}')
    allowed = fields(setting, shape)
    if stage == 'fit' and allowed:
        freedom = allowed
    elif stage in {'fixed', 'switch', 'unavailable'}:
        freedom = ()
    elif stage in TERMS and stage not in allowed:
        freedom = (*allowed, stage)
    else:
        raise ValueError(f'Unknown shape case stage {stage!r}')
    return {
        'project.edi': b'_edi.schema_version 3\n_metadata.name crystallite\n',
        'analysis/analysis.edi': (
            b'_edi.schema_version 3\n_fitting_mode.type single\n_minimizer.max_iterations 1\n'
        ),
        'structures/phase.edi': _structure(setting).encode('ascii'),
        'experiments/pattern.edi': _experiment(shape, freedom, switch=stage == 'switch').encode(
            'ascii'
        ),
    }


def materialize(root: Path, case_id: str) -> Path:
    """Write the selected independent fixture into an empty working directory."""
    for name, content in project_files(case_id).items():
        target = root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    return root
