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


def structure_document(setting, phase='phase', *, dilation=1.0):
    symbol, number, setting_code, cell = CELLS[setting]
    if dilation != 1.0:
        cell = tuple(value * dilation for value in cell[:3]) + cell[3:]
    names = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    cell_text = ''.join(f'_cell.{key} {value}\n' for key, value in zip(names, cell, strict=True))
    space_group = f"_space_group.name_h_m '{symbol}'\n_space_group.it_number {number}\n"
    if setting_code:
        space_group += f'_space_group.coord_system_code {setting_code}\n'
    return (
        f'data_{phase}\n_edi.schema_version 3\n'
        + cell_text
        + space_group
        + 'loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n'
        '_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.occupancy\n'
        '_atom_site.adp_iso\n_atom_site.adp_type\n_atom_site.wyckoff_letter\n'
        '_atom_site.multiplicity\nSi Si 0 0 0 1 0.3 Biso a 1\n'
    )


def _experiment(setting, shape, freedom, *, switch):
    experiment = """\
data_pattern
_edi.schema_version 6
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
_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u 0.01
_instrument_profile.broad_gauss_v 0
_instrument_profile.broad_gauss_w 0.01
_instrument_profile.broad_lorentz_x 0
_instrument_profile.broad_lorentz_y 0
_peak_profile.cutoff_widths 20
_absorption.type none
"""
    # Instrument and phase scale provide both fixed and free survivors of a shape switch.
    experiment += '_instrument.calib_twotheta_offset ' + ('0.01()' if switch else '0') + '\n'
    experiment += 'loop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 0.005\n'
    models = {
        'structure_id': 'phase',
        'size_model': 'isotropic' if switch else 'shape',
        'strain_model': 'isotropic' if switch else 'none',
    }
    if switch:
        models.update(
            size_gauss='0',
            size_lorentz='0.25()',
            strain_gauss='0',
            strain_lorentz='0.01()',
        )
    experiment += cif_loop('microstructure', [models])
    if not switch:
        geometry = {'structure_id': 'phase', 'shape': shape}
        if shape == 'cylinder' and setting == 'orthorhombic':
            geometry['shape_axis'] = 'c'
        allowed = set(fields(setting, shape)) | set(freedom)
        # The unavailable cubic cylinder still needs a complete input for the domain refusal.
        if not allowed:
            allowed.update(('length_1', 'length_3', 'size_tau'))
        for key, value in VALUES.items():
            if key in allowed:
                geometry[key] = f'{value}()' if key in freedom else str(value)
        experiment += cif_loop('microstructure_shape', [geometry])
    experiment += (
        'loop_\n_data.two_theta\n_data.id\n_data.intensity_meas\n_data.intensity_meas_su\n'
    )
    return experiment + ''.join(
        f'{15 + index / 4:g} {index + 1} {100 + index % 17} 1\n' for index in range(361)
    )


def cif_loop(category, rows):
    if not rows:
        return ''
    columns = dict.fromkeys(key for row in rows for key in row)
    return (
        'loop_\n'
        + ''.join(f'_{category}.{key}\n' for key in columns)
        + ''.join(' '.join(row.get(key, '.') for key in columns) + '\n' for row in rows)
    )


def project_files(case_id):
    """Describe the exact starting files for a declared fit or app edit."""
    if case_id in WRITE_CASES:
        return _writing_project(case_id)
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
        'structures/phase.edi': structure_document(setting).encode('ascii'),
        'experiments/pattern.edi': _experiment(
            setting, shape, freedom, switch=stage == 'switch'
        ).encode('ascii'),
    }


def materialize(root: Path, case_id: str) -> Path:
    """Write the selected independent fixture into an empty working directory."""
    for name, content in project_files(case_id).items():
        target = root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    return root


# Contract rows from the owner's model-applicability rule. Numbers are deliberately distinct.
CATEGORIES = (
    'microstructure',
    'microstructure_shape',
    'microstructure_size_coefficient',
    'microstructure_strain_coefficient',
)
CUBIC_SHAPE = {'structure_id': 'cube', 'shape': 'ellipsoid', 'length_1': '29', 'size_tau': '1.14'}
WRITE_CASES = {
    'write-empty': {},
    'write-cube': {
        'microstructure': [
            {'structure_id': 'cube', 'size_model': 'shape', 'strain_model': 'none'}
        ],
        'microstructure_shape': [CUBIC_SHAPE],
    },
    'write-mixed': {
        'microstructure': [
            {'structure_id': 'cube', 'size_model': 'shape', 'strain_model': 'none'},
            {'structure_id': 'rod', 'size_model': 'shape', 'strain_model': 'none'},
            {
                'structure_id': 'wide',
                'size_model': 'isotropic',
                'strain_model': 'none',
                'size_gauss': '0.012',
                'size_lorentz': '0.076',
            },
            {
                'structure_id': 'strained',
                'size_model': 'none',
                'strain_model': 'isotropic',
                'strain_gauss': '0.009',
                'strain_lorentz': '0.028',
            },
            {
                'structure_id': 'harmonic',
                'size_model': 'harmonic',
                'strain_model': 'none',
                'size_mixing': '0.63',
            },
            {
                'structure_id': 'stephens',
                'size_model': 'none',
                'strain_model': 'stephens',
                'strain_mixing': '0.72',
            },
        ],
        'microstructure_shape': [
            CUBIC_SHAPE,
            {
                'structure_id': 'rod',
                'shape': 'cylinder',
                'shape_axis': 'b',
                'length_1': '17',
                'length_3': '26',
                'size_tau': '1.1',
            },
        ],
        'microstructure_size_coefficient': [
            # K00 is the degree-zero constant in the cubic harmonic basis.
            {'structure_id': 'harmonic', 'basis_label': 'K00', 'value': '31'},
        ],
        'microstructure_strain_coefficient': [
            {'structure_id': 'stephens', 'basis_label': 'S400', 'value': '12'},
            {'structure_id': 'stephens', 'basis_label': 'S220', 'value': '3'},
        ],
    },
}
# The inputs above have the older file mark, with the coefficients in the units of that time.
# A save writes plain units: K00 in 1/angstrom (times 1e-3), S_HKL as the variance of 1/d^2
# (times 4e-12).
WRITTEN_COEFFICIENTS = {'K00': '0.031', 'S400': '4.8e-11', 'S220': '1.2e-11'}
WRITTEN_MODELS = {
    case: {
        category: [
            {**row, 'value': WRITTEN_COEFFICIENTS[row['basis_label']]} if 'value' in row else row
            for row in rows
        ]
        for category, rows in categories.items()
    }
    for case, categories in WRITE_CASES.items()
}


def _writing_project(case_id):
    documents = project_files('cubic-m3m--ellipsoid--switch')
    del documents['structures/phase.edi']
    experiment = documents['experiments/pattern.edi'].decode('ascii')
    input_head = experiment.split('loop_\n_linked_structure.', 1)[0]
    input_data = 'loop_\n_data.' + experiment.split('loop_\n_data.', 1)[1]
    phases = ('inactive',)
    models = WRITE_CASES[case_id]
    phases += tuple(row['structure_id'] for row in models.get('microstructure', ()))
    for phase in phases:
        setting = 'orthorhombic' if phase == 'rod' else 'cubic-m3m'
        documents[f'structures/{phase}.edi'] = structure_document(setting, phase).encode('ascii')
    links = cif_loop(
        'linked_structure', [{'structure_id': phase, 'scale': '0.005'} for phase in phases]
    )
    # Seed a linked no-model row as valid enum selections in the mixed input.
    if case_id == 'write-mixed':
        models = {
            **models,
            'microstructure': [
                *models['microstructure'],
                {'structure_id': 'inactive', 'size_model': 'none', 'strain_model': 'none'},
            ],
        }
    # Valid CIF input may spell unused cells as dots. A save must drop a column
    # when every cell is inapplicable, even when the input declared that column.
    tables = ''.join(
        cif_loop(category, [dict(row, **extra) for row in models.get(category, ())])
        for category, extra in (
            ('microstructure', {'size_mixing': '.'} if case_id == 'write-cube' else {}),
            ('microstructure_shape', {'angle_2': '.'}),
            ('microstructure_size_coefficient', {}),
            ('microstructure_strain_coefficient', {}),
        )
    )
    documents['experiments/pattern.edi'] = (input_head + links + tables + input_data).encode(
        'ascii'
    )
    return documents
