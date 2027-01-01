"""Independent isolated cubic reflection and normalized Npr line shapes."""

import hashlib
import json
import math
import re
from pathlib import Path

import numpy as np

TOKENS = (
    'cwl-gaussian',
    'cwl-lorentzian',
    'cwl-pseudo-voigt',
    'cwl-pseudo-voigt-berar-baldinozzi',
    'cwl-tch-pseudo-voigt',
    'cwl-tch-pseudo-voigt-fcj',
)
RETIRED = ('cwl-thompson-' + 'cox-hastings', 'cwl-pseudo-voigt-berar-' + 'baldinozzi-asymmetry')
U, V, W = 0.061, -0.027, 0.085
ETA, SLOPE = 0.23, 0.0031


def geometry(wavelength=1.54):
    theta = math.asin(wavelength / 8)
    centre = math.degrees(2 * theta)
    width = math.sqrt(U * math.tan(theta) ** 2 + V * math.tan(theta) + W)
    grid = centre + width * np.array([-1.4, -0.8, -0.31, 0, 0.27, 0.75, 1.3])
    # Na scattering length: the committed FullProf-compatible Sears table, in fm.
    area = 6 * 3.63**2 * 0.01 / (math.sin(theta) * math.sin(2 * theta))
    return centre, width, grid, area


def shape(delta, width, eta):
    gaussian = (
        math.sqrt(4 * math.log(2) / math.pi)
        / width
        * np.exp(-4 * math.log(2) * (delta / width) ** 2)
    )
    lorentzian = 2 / (math.pi * width) / (1 + 4 * (delta / width) ** 2)
    return (1 - eta) * gaussian + eta * lorentzian


def selector(token):
    return token.replace('-', '_') if token in {*TOKENS, 'cwl-pseudo-voigt-fcj'} else token


def tag(field):
    category = 'peak_profile' if field.startswith('mixing_eta_') else 'instrument_profile'
    return f'_{category}.{field}'


def write_project(root, token, wavelength=1.54, extra=''):
    root = Path(root)
    (root / 'structures').mkdir(parents=True)
    (root / 'experiments').mkdir()
    (root / 'structures/phase.edi').write_text(
        """data_phase
_edi.schema_version 3
_cell.length_a 4
_cell.length_b 4
_cell.length_c 4
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "P m -3 m"
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
Na Na a Biso 0 0 0 1 0
"""
    )
    _, _, grid, _ = geometry(wavelength)
    if token in RETIRED or token.startswith('cwl-tch-'):
        extra = (
            '_instrument_profile.broad_lorentz_x 0\n_instrument_profile.broad_lorentz_y 0\n'
            + extra
        )
    if token.endswith('-fcj') or token == RETIRED[0]:
        extra += '_instrument_profile.asym_fcj_sl .08\n_instrument_profile.asym_fcj_dl .08\n'
    text = (
        'data_bank\n_edi.schema_version 6\n'
        '_experiment_type.beam_mode "constant wavelength"\n'
        '_scattering_source.neutron_scattering_length sears1992\n'
        f'_peak_profile.function {selector(token)}\n_instrument_profile.broad_gauss_u {U}\n'
        f'_instrument_profile.broad_gauss_v {V}\n_instrument_profile.broad_gauss_w {W}\n'
        '_peak_profile.cutoff_widths 8\n'
        f'_instrument.setup_wavelength {wavelength}\n'
        '_instrument.calib_twotheta_offset 0\n'
        + extra
        + '\nloop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 1\n'
        'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
    )
    text += ''.join(f'{x:.17g} 0 1\n' for x in grid)
    (root / 'experiments/bank.edi').write_text(text)
    return root


def mixing_parameters(peak):
    intercepts = ('mixing_eta', 'mixing_eta_0', 'eta', 'eta_0')
    slopes = ('mixing_x', 'mixing_eta_1', 'eta_x', 'eta_slope')
    intercept = next((getattr(peak, name) for name in intercepts if hasattr(peak, name)), None)
    slope = next((getattr(peak, name) for name in slopes if hasattr(peak, name)), None)
    assert intercept is not None, 'Plain pseudo-Voigt must expose a dictionary eta intercept'
    assert slope is not None, 'Plain pseudo-Voigt must expose a dictionary eta slope'
    return intercept, slope


RETIRED_PATTERN = re.compile('|'.join(re.escape(token) + r'(?![a-z-])' for token in RETIRED))
# The lines that keep a retired spelling in files that change otherwise. Each stands there once.
HISTORICAL_LINES = {
    # diffraction-lib's own names, where its projects are read.
    'tools/comparison/run_diffraction_lib.py': (
        f"    'cwl_tch_pseudo_voigt_fcj': '{RETIRED[0]}',\n",
        f"CALCULATOR = {{'{RETIRED[0]}': 'crysfml'}}\n",
    ),
    # The refusal of an old project. The digests beside it are pinned again with the saved values.
    'tests/fixtures/fittability/saved-main.json': (
        (
            '    "tests/fixtures/cwl_family/rename_inputs/fcj": "SchemaValidationError: <path>: '
            f"unsupported _peak.type '{RETIRED[0]}' "
            '(not a shipped or registered profile token)",\n'
        ),
    ),
}


def retired_hits(paths):
    return [
        str(path)
        for path in paths
        if path.is_file()
        and RETIRED_PATTERN.search(path.read_bytes().decode('utf-8', errors='ignore'))
    ]


def migration_hits(paths, root):
    fixture = root / 'tests/fixtures/cwl_family'
    hashes = json.loads((fixture / 'rename-input-sha256.json').read_text())
    historical = fixture / 'rename_inputs/fcj/experiments/bank.edi'
    # This capture is never taken again and includes the old reader's refusal text.
    # Only its complete recorded content is historical; an edit is scanned normally.
    captures = {
        'tests/fixtures/fittability/saved-before-rounded.json': (
            '525fbf23cc06e638b1ded8f331384328b5747bd6860b6a225f26c2e67d566a55'
        ),
    }
    allowed = {historical: hashes['fcj/experiments/bank.edi']}
    allowed.update({root / name: digest for name, digest in captures.items()})
    candidates = [
        path
        for path in paths
        if not (
            path in allowed
            and path.is_file()
            and not path.is_symlink()
            and hashlib.sha256(path.read_bytes()).hexdigest() == allowed[path]
        )
    ]
    hits = retired_hits(candidates)
    for name, lines in HISTORICAL_LINES.items():
        path = root / name
        if str(path) in hits and not path.is_symlink():
            text = path.read_text(encoding='utf-8')
            if all(text.count(line) == 1 for line in lines):
                for line in lines:
                    text = text.replace(line, '', 1)
                if not RETIRED_PATTERN.search(text):
                    hits.remove(str(path))
    return hits
