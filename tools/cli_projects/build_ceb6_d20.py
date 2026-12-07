# SPDX-License-Identifier: BSD-3-Clause
"""Build the CeB6 D20 project: a two-k magnetic structure fitted to a measured difference pattern.

CeB6 orders below 2.3 K in a structure with propagation vectors of the stars of (1/4, 1/4, 0) and
(1/4, 1/4, 1/2). The data are FullProf's example ``cedif4rf``: the D20 (ILL) pattern at 0.06 K
minus the one at 3.8 K, so only the magnetic Bragg peaks remain. The model is FullProf's
``cedif4rf.pcr``, which describes the order as four Fourier waves; here it is the commensurate
magnetic structure of the 4a x 4b x 2c cell that the same two propagation vectors give, BNS
55.360 P_abam.

The script reads the vendored ``data/cedif4rf.pcr`` and ``data/cedif4rf.dat``, writes the parent
Pm-3m structure and the experiment, adds the 55.360 candidate with edi's own magnetic search, and
writes the case's project. The moments are fitted directly, so the candidate's symmetry-mode
family is left out.

    python tools/cli_projects/build_ceb6_d20.py
"""

from __future__ import annotations

import re
import sys
import tempfile
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[2]
CASE = 'pd-neut-cwl_ceb6-d20'
FOLDER = ROOT / 'docs' / 'user' / 'cli' / CASE
PARENT = 'ceb6'
K = ['1/4,1/4,0', '1/4,1/4,1/2']
BNS = '55.360'
# The group has four embeddings in the 4a x 4b x 2c cell; the second puts the Ce moments on two
# orbits of the form (-My, My, 0), as FullProf's two pairs of waves do. child_structure checks it.
EMBEDDING = 2
# FullProf scales intensities per parent cell; edi per magnetic cell, which holds 32 of them.
CELLS = 32
# Where the fit starts: both moments at 0.2 uB along their fixed direction, eta 0.3.
START = {'moment': 0.2, 'eta_0': 0.3}

PROJECT = """\
_edi.schema_version 3

_metadata.name pd-neut-cwl_ceb6-d20
_metadata.title "CeB₆ [P_abam] · D20 @ ILL"
_metadata.description "Difference pattern · two propagation vectors, (¼, ¼, 0) and (¼, ¼, ½)"
_metadata.authors .
"""

ANALYSIS = """\
_edi.schema_version 3

_fitting_mode.type single

_minimizer.type crysta
"""


def pcr_value_line(lines: list[str], header: str) -> list[str]:
    """The fields of the line after the comment line that starts with `header`."""
    for i, line in enumerate(lines):
        if line.lstrip().startswith(header):
            return lines[i + 1].split()
    msg = f'cedif4rf.pcr has no line {header!r}'
    raise ValueError(msg)


def read_pcr(text: str) -> dict:
    lines = text.splitlines()
    instrument = pcr_value_line(lines, '! Lambda1')
    zero = pcr_value_line(lines, '!  Zero')
    widths = pcr_value_line(lines, '!       U')
    cell = pcr_value_line(lines, '!     a ')
    asymmetry = pcr_value_line(lines, '!  Pref1')
    start = lines.index('!2Theta/TOF/E(Kev)   Background  for Pattern#  1')
    background = []
    for line in lines[start + 1 :]:
        fields = line.split()
        if len(fields) != 3:
            break
        background.append((fields[0], fields[1]))
    start = next(i for i, line in enumerate(lines) if line.startswith('! Excluded regions'))
    excluded = []
    for line in lines[start + 1 :]:
        fields = line.split()
        if len(fields) != 2:
            break
        excluded.append((fields[0], fields[1]))
    scale = pcr_value_line(lines, '!  Scale')[0]
    return {
        'wavelength': instrument[0],
        'mu_r': instrument[6],
        'asym_limit': instrument[7],
        'zero': zero[0],
        'u': widths[0],
        'v': widths[1],
        'w': widths[2],
        'a': cell[0],
        # FullProf's P1..P4 carried to the Bérar-Baldinozzi coefficients as the PbSO4 example does:
        # (-P1 - 3 P2, -P2, -P3 - 3 P4, -P4).
        'beba': (
            -float(asymmetry[2]) - 3 * float(asymmetry[3]),
            -float(asymmetry[3]),
            -float(asymmetry[4]) - 3 * float(asymmetry[5]),
            -float(asymmetry[5]),
        ),
        'scale': float(scale),
        'background': background,
        'excluded': excluded,
    }


def read_dat(text: str) -> list[tuple[str, str, str]]:
    rows = []
    for line in text.splitlines():
        if line.startswith('!') or not line.strip():
            continue
        two_theta, intensity, su = line.split()
        rows.append((two_theta, intensity, su))
    return rows


def number(value: float) -> str:
    return f'{value:.6g}'


def parent_structure(pcr: dict) -> str:
    a = pcr['a']
    return f"""\
data_{PARENT}

_edi.schema_version 3

_space_group.name_h_m "P m -3 m"
_space_group.it_number 221

_cell.length_a {a}
_cell.length_b {a}
_cell.length_c {a}
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90

loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ce Ce 0 0 0 a 1 0 Biso
B B 0.1993 0.5 0.5 f 1 0 Biso

loop_
_scattering_length.type_symbol
_scattering_length.length_fm
Ce 0
B 0
"""


def experiment(pcr: dict, data: list[tuple[str, str, str]]) -> str:
    a0, b0, a1, b1 = pcr['beba']
    lines = [
        'data_d20',
        '',
        '_edi.schema_version 3',
        '',
        '_experiment_type.sample_form powder',
        '_experiment_type.beam_mode "constant wavelength"',
        '_experiment_type.radiation_probe neutron',
        '_experiment_type.scattering_type bragg',
        '',
        '_peak.type cwl-pseudo-voigt-berar-baldinozzi',
        '_peak.cutoff_fwhm 6',
        f'_peak.broad_gauss_u {pcr["u"]}',
        f'_peak.broad_gauss_v {pcr["v"]}',
        f'_peak.broad_gauss_w {pcr["w"]}',
        f'_peak.mixing_eta_0 {START["eta_0"]}()',
        '_peak.mixing_eta_1 0',
        f'_peak.asym_beba_a0 {number(a0)}',
        f'_peak.asym_beba_b0 {number(b0)}',
        f'_peak.asym_beba_a1 {number(a1)}',
        f'_peak.asym_beba_b1 {number(b1)}',
        f'_peak.asym_beba_limit {pcr["asym_limit"]}',
        '',
        '_instrument.name D20',
        '_instrument.facility ILL',
        f'_instrument.setup_wavelength {pcr["wavelength"]}',
        f'_instrument.calib_twotheta_offset {pcr["zero"]}',
        '',
        '_absorption.type cylinder-lobanov',
        f'_absorption.mu_r {pcr["mu_r"]}',
        '',
        'loop_',
        '_linked_structure.structure_id',
        '_linked_structure.scale',
        f'{PARENT} 1',
        '',
        '_background.type line-segment',
        '',
        'loop_',
        '_background.id',
        '_background.position',
        '_background.intensity',
    ]
    lines += [f'{i} {x} {y}' for i, (x, y) in enumerate(pcr['background'], 1)]
    lines += ['', 'loop_', '_excluded_region.id', '_excluded_region.start', '_excluded_region.end']
    lines += [f'{i} {x} {y}' for i, (x, y) in enumerate(pcr['excluded'], 1)]
    lines += ['', 'loop_', '_data.two_theta', '_data.intensity_meas', '_data.intensity_meas_su']
    lines += [' '.join(row) for row in data]
    return '\n'.join(lines) + '\n'


def write(folder: Path, files: dict[str, str]) -> None:
    for name, text in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')


def without_mode_family(text: str) -> str:
    """The structure without its symmetry-mode items and loops, so its moments are the state."""
    blocks = re.split(r'\n(?=loop_\n|_)', text)
    kept = []
    for block in blocks:
        first = block.split('\n', 2)[1] if block.startswith('loop_\n') else block
        if first.startswith('_iso_'):
            continue
        kept.append(block)
    return '\n'.join(kept)


def child_structure(text: str) -> str:
    text = without_mode_family(text)
    for column in ('spherical_modulus', 'spherical_polar', 'spherical_azimuthal'):
        text, count = re.subn(rf'^_atom_site_moment\.{column}\n', '', text, flags=re.MULTILINE)
        if count != 1:
            msg = f'the candidate has no _atom_site_moment.{column} column'
            raise ValueError(msg)
    start = START['moment']

    def moment(match: re.Match[str]) -> str:
        return f'{match.group(1)} {-start} {start}() 0 -My,My,0'

    text, count = re.subn(
        r'^(Ce_\d+) \S+ \S+ \S+ -My,My,0(?: \S+)*$', moment, text, flags=re.MULTILINE
    )
    if count != 2:
        msg = f'expected two Ce moment rows of the form -My,My,0, found {count}'
        raise ValueError(msg)
    text, count = re.subn(
        r'^(_magnetic_form_factor\.ion\n(?:_\S+\n)*)Ce \S+', r'\1Ce Ce3+', text, flags=re.MULTILINE
    )
    if count != 1:
        msg = 'the candidate has no Ce magnetic form-factor row'
        raise ValueError(msg)
    return text


def main() -> None:
    pcr = read_pcr((FOLDER / 'data' / 'cedif4rf.pcr').read_text(encoding='ascii'))
    data = read_dat((FOLDER / 'data' / 'cedif4rf.dat').read_text(encoding='ascii'))
    with tempfile.TemporaryDirectory() as scratch:
        parent = Path(scratch) / 'parent'
        write(
            parent,
            {
                'project.edi': PROJECT,
                'analysis/analysis.edi': ANALYSIS,
                f'structures/{PARENT}.edi': parent_structure(pcr),
                'experiments/d20.edi': experiment(pcr, data),
            },
        )
        project = edi.Project.load(str(parent))
        graph = edi.magnetic_candidate_graph(project, PARENT, K, None, False)
        nodes = [
            i
            for i, node in enumerate(graph.nodes)
            if node['bns'] == BNS and node['embedding'] == EMBEDDING
        ]
        if len(nodes) != 1:
            msg = f'expected one candidate {BNS} embedding {EMBEDDING}, found {len(nodes)}'
            raise ValueError(msg)
        edi.add_magnetic_candidates(project, PARENT, graph, nodes, False)
        added = Path(scratch) / 'added'
        project.save_as(str(added))
        project_dir = FOLDER / 'project'
        for path in sorted(added.rglob('*.edi')):
            name = path.relative_to(added).as_posix()
            text = path.read_text(encoding='utf-8')
            # The records as written here: a save adds its own timestamps.
            if name == 'project.edi':
                text = PROJECT
            elif name == 'analysis/analysis.edi':
                text = ANALYSIS
            elif name.startswith('structures/') and name != f'structures/{PARENT}.edi':
                text = child_structure(text)
            elif name == 'experiments/d20.edi':
                child = f'{PARENT}_{BNS.replace(".", "_")}'
                scale = f'{pcr["scale"] / CELLS**2:.12g}'
                text, count = re.subn(
                    rf'^{child} \S+( .*)$', rf'{child} {scale}\1', text, flags=re.MULTILINE
                )
                if count != 1:
                    msg = f'the experiment does not link {child}'
                    raise ValueError(msg)
            write(project_dir, {name: text})
    print(f'wrote {project_dir.relative_to(ROOT)}')


if __name__ == '__main__':
    sys.exit(main())
