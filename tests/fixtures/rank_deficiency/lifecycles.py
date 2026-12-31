"""Small analytic projects for rank diagnostics after fit, selection and reload."""

from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.c13_t6_background.project import materialize as background_project
from tests.fixtures.rank_deficiency import fit_participation
from tests.fixtures.rank_deficiency.project import materialize as rank_project

CASES = {
    'perfect',
    'equal',
    'below',
    'near',
    'scan',
    'pooled',
    'joint',
    'measured-only',
    'moment',
    'partial-moment',
    'scan-zero',
    'pooled-zero',
    'joint-zero',
    'two-phases',
}
STAGED_CASES = {'staged-zero', 'staged-near', 'staged-below', 'staged-equal'}


def constant(root, case):
    offsets = [-1, -1, -1, 3]
    mean = {'perfect': 4, 'equal': 2, 'below': 1.875}[case]
    # With one constant column, X'X=4. SSE=12 and 3 dof give s.u.=1;
    # at mean=2 this is exactly the inclusive significance boundary.
    return background_project(
        root,
        {
            'project': 'pd-neut-cwl-linear',
            'type': 'polynomial',
            'origin': 40,
            'coefficients': [4],
        },
        [40, 48, 56, 64],
        [mean] * 4 if case == 'perfect' else [mean + d for d in offsets],
        free=[0],
        coefficients=[4],
    )


def two_phases(root):
    """Two linked structures that differ in name only, so their free scales have equal columns."""
    x = [20 + i / 5 for i in range(61)]
    # a = 4.156885, wavelength 1.54: the 100 and 110 lines are at 21.35 and 30.37 degrees.
    observed = [
        10 + 100 * 2 ** (-4 * (t - 21.35) ** 2) + 60 * 2 ** (-4 * (t - 30.37) ** 2) + (-1) ** i
        for i, t in enumerate(x)
    ]
    background_project(
        root,
        {
            'project': 'pd-neut-cwl-linear',
            'type': 'polynomial',
            'origin': 40,
            'coefficients': [10],
        },
        x,
        observed,
    )
    bank = root / 'experiments/experiment.edi'
    text = bank.read_text().replace('_peak.broad_gauss_w 0.01', '_peak.broad_gauss_w 1')
    bank.write_text(text.replace('structure 0\n', 'structure 0.1()\nsecond 0.1()\n', 1))
    structure = root / 'structures/structure.edi'
    (structure.parent / 'second.edi').write_text(
        structure.read_text().replace('data_structure', 'data_second', 1)
    )
    return root


def add_determined_bank(root):
    with TemporaryDirectory() as work:
        # Unit weights and residuals [-1,-1,-1,3] give a mean of 8 and s.u. 1.
        bank = background_project(
            Path(work) / 'anchor',
            {'project': 'pd-neut-cwl-linear', 'type': 'polynomial', 'origin': 40},
            [40, 48, 56, 64],
            [7, 7, 7, 11],
            free=[0],
            coefficients=[4],
        )
        text = (bank / 'experiments/experiment.edi').read_text()
        (root / 'experiments/anchor.edi').write_text(
            text.replace('data_experiment\n', 'data_anchor\n', 1).replace(
                'structure 0\n', 'anchor_structure 0\n', 1
            )
        )
        structure = (bank / 'structures/structure.edi').read_text()
        (root / 'structures/anchor_structure.edi').write_text(
            structure.replace('data_structure\n', 'data_anchor_structure\n', 1)
        )
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type single', '_fitting_mode.type independent')
    )
    return root


def background_state(project, bank='experiment'):
    return [
        (term.coef.value, term.coef.uncertainty, term.coef.free)
        for term in project.experiments[bank].background_terms
    ]


def moment(root):
    constant(root, 'below')
    structure = root / 'structures/structure.edi'
    text = structure.read_text().replace('P m -3 m', 'P 1')
    text = text.replace('La La a Biso 0 0 0 1 0.5', 'Co Co a Biso 0 0 0 1 0.5')
    structure.write_text(
        text
        + """
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_magnetic_form_factor.type_symbol
_magnetic_form_factor.ion
Co Co2+
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
Co 1() 2 3
"""
    )
    return root


def staged_project(root, case):
    create = rank_project if case in {'zero', 'near'} else constant
    return add_determined_bank(create(root, case))


def materialize(root, case):
    if case in {'perfect', 'equal', 'below'}:
        return constant(root, case)
    if case in {'moment', 'partial-moment'}:
        moment(root)
        if case == 'partial-moment':
            structure = root / 'structures/structure.edi'
            # The orthogonal moment (0,3,4) has no norm or polar sensitivity
            # to x at zero. The known y and z s.u. are .2 and .3.
            structure.write_text(
                structure.read_text().replace(
                    'Co 1() 2 3',
                    '_atom_site_moment.crystalaxis_y_uncertainty\n'
                    '_atom_site_moment.crystalaxis_z_uncertainty\n'
                    'Co 0() 3 4 0.2 0.3',
                )
            )
        return root
    if case == 'near':
        return rank_project(root, 'near')
    if case == 'two-phases':
        return two_phases(root)
    case, zero, _ = case.partition('-zero')
    if zero:
        materialize(root, 'perfect')
    else:
        rank_project(root, 'near')
    analysis = root / 'analysis/analysis.edi'
    bank = root / 'experiments/experiment.edi'
    mode = {'scan': 'sequential', 'pooled': 'independent'}.get(case, 'joint')
    settings = analysis.read_text().replace(
        '_fitting_mode.type single', f'_fitting_mode.type {mode}'
    )
    if case == 'scan':
        scan = root / 'scan'
        scan.mkdir()
        delimiter = '_data.intensity_meas_su\n'
        rows = bank.read_text().split(delimiter, 1)[1]
        (scan / 'first.xy').write_text(rows)
        if zero:
            # The later point fluctuates around the same constant and has
            # positive fitted residual variance.
            later = '40 4 1\n48 3 1\n56 5 1\n64 4 1\n'
        else:
            with TemporaryDirectory() as work:
                source = rank_project(Path(work) / 'determined', 'determined')
                later = (source / 'experiments/experiment.edi').read_text().split(delimiter, 1)[1]
        (scan / 'later.xy').write_text(later)
        settings += '\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xy\n'
    else:
        text = bank.read_text()
        bank.unlink()
        (bank.parent / '0_alpha.edi').write_text(
            text.replace('data_experiment', 'data_alpha', 1)
            if case != 'measured-only'
            else (
                text
                .split('loop_\n_data.two_theta')[0]
                .replace('data_experiment', 'data_alpha', 1)
                .replace('()', '')
                + '_data_range.two_theta_min 40\n_data_range.two_theta_max 80\n'
                + '_data_range.two_theta_step 5\n'
            )
        )
        omega = text.replace('data_experiment', 'data_omega', 1)
        if case == 'pooled':
            structure = root / 'structures/structure.edi'
            (structure.parent / 'second.edi').write_text(
                structure.read_text().replace('data_structure', 'data_second', 1)
            )
            omega = omega.replace('structure 0', 'second 0')
        (bank.parent / '1_omega.edi').write_text(omega)
    analysis.write_text(settings)
    return root


def project_files(case):
    if case in fit_participation.CASES:
        return fit_participation.project_files(case)
    if case not in CASES | STAGED_CASES:
        return {}
    with TemporaryDirectory() as work:
        if case in STAGED_CASES:
            source = staged_project(Path(work) / case, case.removeprefix('staged-'))
        else:
            source = materialize(Path(work) / case, case)
        return {
            file.relative_to(source).as_posix(): file.read_bytes()
            for file in source.rglob('*')
            if file.is_file()
        }
