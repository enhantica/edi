"""One report field family per physically unobserved fit direction."""

import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.rank_deficiency.lifecycles import materialize as linear
from tests.fixtures.shape_freedom.generate import cif_loop

CASES = {
    'cosio-profile',
    'instrument',
    'absorption',
    'extinction',
    'peak_profile',
    'instrument_profile',
    'microstructure',
    'microstructure_size_coefficient',
    'microstructure_strain_coefficient',
    'microstructure_shape',
    'cell',
    'atom_site',
    'atom_site_aniso',
}


def cosio_profile(root):
    # For Gaussian widths, sec²(theta) = 1 + tan²(theta), so Gs
    # duplicates the sum of the U and W effects on this measured pattern.
    examples = Path(__file__).resolve().parents[3] / 'tests/fixtures/projects'
    source = examples / 'pd-neut-cwl_cosio-d20/project'
    shutil.copytree(source, root)
    for path in (root / 'structures').glob('*.edi'):
        path.write_text(path.read_text().replace('()', ''))
    bank = root / 'experiments/d20.edi'
    delimiter = '_data.intensity_meas_su\n'
    model, data = bank.read_text().replace('()', '').split(delimiter, 1)
    model = model.replace('broad_gauss_u 0.2', 'broad_gauss_u 0.2()')
    model = model.replace('broad_gauss_w 0.4', 'broad_gauss_w 0.4()')
    microstructure = cif_loop(
        'microstructure',
        [
            {
                'structure_id': 'cosio',
                'size_model': 'isotropic',
                'size_gauss': '0.04()',
                'strain_model': 'none',
            }
        ],
    )
    first, second = model.split('loop_\n_data.two_theta', 1)
    rows = data.splitlines()[::4]
    bank.write_text(
        first
        + microstructure
        + 'loop_\n_data.two_theta'
        + second
        + delimiter
        + '\n'.join(rows)
        + '\n'
    )
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().split('loop_', 1)[0] + '_minimizer.max_iterations 4\n'
    )
    return root


def materialize(root, case):
    if case == 'cosio-profile':
        return cosio_profile(root)
    # A fixed zero phase scale leaves only the measured constant background.
    # Powder peak and structure derivatives therefore vanish identically.
    linear(root, 'perfect')
    bank = root / 'experiments/experiment.edi'
    text = bank.read_text()
    extra = ''
    if case == 'instrument':
        text = text.replace(
            '_instrument.calib_twotheta_offset 0', '_instrument.calib_twotheta_offset 0.1()'
        )
    elif case == 'absorption':
        extra = '_absorption.type cylinder-hewat\n_absorption.mu_r 0.2()\n'
    elif case == 'peak_profile':
        text = text.replace('cwl-tch-pseudo-voigt', 'cwl-pseudo-voigt')
        text = text.replace('_peak.broad_lorentz_x 0\n_peak.broad_lorentz_y 0\n', '')
        extra = '_peak_profile.mixing_eta_0 0.3()\n_peak_profile.mixing_eta_1 0\n'
    elif case == 'instrument_profile':
        text = text.replace('_peak.broad_gauss_w 0.01', '_peak.broad_gauss_w 0.01()')
    elif case == 'microstructure':
        extra = cif_loop(
            'microstructure',
            [
                {
                    'structure_id': 'structure',
                    'size_model': 'isotropic',
                    'size_gauss': '0.2()',
                    'strain_model': 'none',
                }
            ],
        )
    elif case in {'microstructure_size_coefficient', 'microstructure_strain_coefficient'}:
        size = case == 'microstructure_size_coefficient'
        extra = cif_loop(
            'microstructure',
            [
                {
                    'structure_id': 'structure',
                    'size_model': 'harmonic' if size else 'none',
                    'strain_model': 'none' if size else 'stephens',
                }
            ],
        )
        extra += cif_loop(
            case,
            [
                {
                    'structure_id': 'structure',
                    'basis_label': 'K00' if size else 'S400',
                    'value': '31()' if size else '12()',
                }
            ],
        )
    elif case == 'microstructure_shape':
        extra = cif_loop(
            'microstructure',
            [
                {
                    'structure_id': 'structure',
                    'size_model': 'shape',
                    'strain_model': 'none',
                }
            ],
        )
        extra += cif_loop(
            'microstructure_shape',
            [
                {
                    'structure_id': 'structure',
                    'shape': 'ellipsoid',
                    'length_1': '16()',
                }
            ],
        )
    structure = root / 'structures/structure.edi'
    model = structure.read_text()
    if case == 'cell':
        model = model.replace('_cell.length_a 4.156885', '_cell.length_a 4.156885()')
    elif case == 'atom_site':
        model = model.replace('La La a Biso 0 0 0 1 0.5', 'La La a Biso 0 0 0 0.8() 0.5')
    elif case == 'atom_site_aniso':
        model = model.replace('La La a Biso 0 0 0 1 0.5', 'La La a Uani 0 0 0 1 0.5')
        model += cif_loop(
            'atom_site_aniso',
            [
                {
                    'id': 'La',
                    'adp_11': '0.02()',
                    'adp_22': '0.02',
                    'adp_33': '0.02',
                    'adp_12': '0',
                    'adp_13': '0',
                    'adp_23': '0',
                }
            ],
        )
    elif case == 'extinction':
        # The same zero-signal construction in the single-crystal report:
        # zero occupancy makes the structure factor and its extinction derivative zero.
        model = model.replace('La La a Biso 0 0 0 1 0.5', 'La La a Biso 0 0 0 0 0.5')
        text = """data_experiment
_edi.schema_version 3
_experiment_type.sample_form 'single crystal'
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode 'constant wavelength'
_instrument.setup_wavelength 0.793
_extinction.type becker-coppens-mixed
_extinction.mosaic_distribution gaussian
_extinction.crystal_radius 0.01
_extinction.domain_radius 10()
_extinction.mosaic_spread 100000
loop_
_linked_structure.structure_id
_linked_structure.scale
structure 1
loop_
_refln.index_h
_refln.index_k
_refln.index_l
_refln.intensity_meas
_refln.intensity_meas_su
1 1 1 4 1
2 0 0 5 1
2 2 0 4 1
"""
    structure.write_text(model)
    bank.write_text(text.replace('loop_\n_data.two_theta', extra + 'loop_\n_data.two_theta'))
    return root


def project_files(case):
    if case not in CASES:
        return {}
    with TemporaryDirectory() as work:
        source = materialize(Path(work) / case, case)
        return {
            file.relative_to(source).as_posix(): file.read_bytes()
            for file in source.rglob('*')
            if file.is_file()
        }
