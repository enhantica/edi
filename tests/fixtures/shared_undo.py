"""Patterns of two phases, by hand: two that share a scale, one whose phases share a size."""

from tests.fixtures.tied_patterns import IRON, SCHEMA, pattern

SCALE = 'linked_structure.iron.scale'
SIZE = 'microstructure.iron.size_lorentz'
CUBE = IRON.replace('data_iron', 'data_cube').replace(' 4\n', ' 4.6\n')
ANGLES = [round(24 + 0.2 * step, 1) for step in range(33)]
# The reflection 100 of each phase, by Bragg's law at the wavelength 2.
CENTRES = {'cube': 25.113, 'iron': 28.955}


def measured(heights, width):
    """Two peaks on the background 5, with a tail as a small crystallite gives."""
    return [
        round(
            5 + sum(h / (1 + ((x - CENTRES[phase]) / width) ** 2) for phase, h in heights.items()),
            2,
        )
        for x in ANGLES
    ]


PATTERNS = {
    'a': measured({'cube': 40, 'iron': 60}, 0.9),
    'b': measured({'cube': 90, 'iron': 150}, 1.1),
}


def shared(name):
    """The analysis that shares ``name`` of the dataset a with the dataset b."""
    return f'loop_\n_parametric_fit_shared.parameter_unique_name\na.{name}\n'


# A constraint that reads the scale of the dataset the Shared list does not name.
READS_COPY = (
    f'loop_\n_alias.id\n_alias.parameter_unique_name\ncopy b.{SCALE}\n'
    'level b.background.left.intensity\n'
    'loop_\n_constraint.id\n_constraint.expression\nlevel "level = 2 * copy"\n'
)
ANALYSES = {
    'scale': shared(SCALE),
    'scale-with-uncertainty': shared(SCALE),
    'scale-read-by-constraint': shared(SCALE) + READS_COPY,
    'size': shared(SIZE),
}


def dataset(name, case):
    text = pattern(name, [0] * 7, '1').partition('_data.intensity_meas_su\n')
    rows = ''.join(f'{x} {y} 1\n' for x, y in zip(ANGLES, PATTERNS[name], strict=True))
    text = ''.join(text[:2]) + rows
    scale = {'scale-with-uncertainty': '1.00(20)', 'size': '1'}.get(case, '1()')
    level = '2' if case == 'scale-read-by-constraint' and name == 'b' else '5'
    size = '0.5()' if case == 'size' else '0.5'
    for before, after in (
        ('left 28 0\nright 30 0\n', f'left 24 {level}\nright 31 5\n'),
        (
            '_linked_structure.scale\niron 1\n',
            (
                f'_linked_structure.scale\n_linked_structure.enabled\n'
                f'iron {scale} true\ncube 1 true\n'
                'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
                '_microstructure.strain_model\n_microstructure.size_gauss\n'
                f'_microstructure.size_lorentz\niron isotropic none 0 {size}\n'
                f'cube isotropic none 0 {size}\n'
            ),
        ),
    ):
        assert text.count(before) == 1, 'The pattern of one phase has this row once'
        text = text.replace(before, after)
    return text


def project_files(name):
    """The files of the project whose folder is named by what it shares."""
    if name not in ANALYSES:
        return {}
    mode = '' if name == 'size' else '_fitting_mode.type joint\n'
    files = {
        'project.edi': SCHEMA + '_metadata.name shared\n',
        'analysis/analysis.edi': SCHEMA + mode + ANALYSES[name],
        'structures/iron.edi': IRON,
        'structures/cube.edi': CUBE,
        'experiments/a.edi': dataset('a', name),
    }
    if name != 'size':
        files['experiments/b.edi'] = dataset('b', name)
    return {path: text.encode() for path, text in files.items()}
