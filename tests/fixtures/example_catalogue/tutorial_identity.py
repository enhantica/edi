"""Identify a literal project path or the generated notebook's adjacent download/load."""

import ast
import re

from tests.fixtures import experiment_blocks
from tests.fixtures.example_catalogue.current_selection import (
    CEB6,
    CERIA_ROUND_ROBIN,
    CERIA_ROUND_ROBIN_SAMPLE,
    HEXAFERRITE,
)
from tests.fixtures.example_catalogue.tutorial_assets import assets
from tests.fixtures.tutorial_cases.install_cell import python_syntax


def load_paths(source):
    tree = ast.parse(python_syntax(source))
    paths = []
    for node in ast.walk(tree):
        if not isinstance(node, ast.Call) or not isinstance(node.func, ast.Attribute):
            continue
        if node.func.attr == 'load' and ast.unparse(node.func.value).endswith('Project'):
            assert len(node.args) == 1 and not node.keywords, (
                'A tutorial must load exactly one identified project without keyword substitutions'
            )
            argument = node.args[0]
            if isinstance(argument, ast.Constant):
                assert isinstance(argument.value, str), (
                    'A direct tutorial load must name a literal project path'
                )
                paths.append(argument.value)
                continue
            paths.append(_download_path(tree, node, argument))
    return paths


def _download_path(tree, load, argument):
    assert isinstance(argument, ast.Name), (
        'A downloaded project must load its assignment name directly'
    )
    # Store/Del includes augmented, annotated, destructuring and loop targets,
    # assignment expressions and deletion, rather than just plain ast.Assign.
    writes = [
        node
        for node in ast.walk(tree)
        if isinstance(node, ast.Name)
        and node.id == argument.id
        and isinstance(node.ctx, (ast.Store, ast.Del))
    ]
    assert len(writes) == 1, (
        'A downloaded project must come from one unambiguous assignment without other writes'
    )
    statements = [
        index
        for index, statement in enumerate(tree.body)
        if (
            isinstance(statement, ast.Expr)
            or (
                isinstance(statement, ast.Assign)
                and len(statement.targets) == 1
                and isinstance(statement.targets[0], ast.Name)
            )
        )
        and statement.value is load
    ]
    assert len(statements) == 1 and statements[0] > 0, (
        'A downloaded project load must be a top-level statement after its download assignment'
    )
    assignment = tree.body[statements[0] - 1]
    assert (
        isinstance(assignment, ast.Assign)
        and len(assignment.targets) == 1
        and assignment.targets[0] is writes[0]
    ), 'A downloaded project load must immediately follow its single-name download assignment'
    value = assignment.value
    assert (
        isinstance(value, ast.Call)
        and ast.unparse(value.func) == 'edi.download_data'
        and len(value.args) == 1
        and isinstance(value.args[0], ast.Constant)
        and isinstance(value.args[0].value, str)
        and len(value.keywords) <= 1
        and all(
            keyword.arg == 'destination'
            and isinstance(keyword.value, ast.Constant)
            and isinstance(keyword.value.value, str)
            for keyword in value.keywords
        )
    ), 'A tutorial must load the result of its own explicitly named collection download'
    return '../cli/' + value.args[0].value + '/project'


def _assert_ceria_downloads(stem, code):
    tree = ast.parse(python_syntax(code))
    statements = [ast.unparse(node) for node in tree.body]
    if stem == CERIA_ROUND_ROBIN:
        workflow = (
            f"""path = edi.download_data('{stem}-annealed', destination='data')
project.structures.add_from_edi_path(path)""",
            f"""path = edi.download_data('{stem}-standard', destination='data')
project.experiments.add_from_edi_path(path)""",
            "standard.save_instrument_file('lemans.irf')",
        )
    else:
        workflow = (
            f"""irf = shutil.copy(
    edi.download_data('{stem}-lemans', destination='data'), 'lemans.irf'
)""",
            f"""path = edi.download_data('{stem}-broadened', destination='data')
project.structures.add_from_edi_path(path)""",
            f"""sample.load_instrument_file(irf)
path = edi.download_data('{stem}-sample-data', destination='data')
sample.data = edi.ExperimentFactory.from_data_path(
    name='observations', data_path=path, beam_mode='constant wavelength', radiation_probe='xray'
).data""",
            'project.experiments.add(sample)',
        )

    def downloads(tree):
        return [
            ast.unparse(node)
            for node in ast.walk(tree)
            if isinstance(node, ast.Call) and ast.unparse(node.func) == 'edi.download_data'
        ]

    expected = [ast.parse(block) for block in workflow]
    assert sorted(downloads(tree)) == sorted(
        call for block in expected for call in downloads(block)
    ), f'{stem} downloads exactly the authored measurement, structure and instrument inputs'
    cursor = 0
    for block in expected:
        steps = [ast.unparse(node) for node in block.body]
        assert steps[0] in statements[cursor:], f'{stem} retains the declared workflow order'
        start = statements.index(steps[0], cursor)
        cursor = start + len(steps)
        assert statements[start:cursor] == steps, (
            f'{stem} consumes each download before replacing its path or admitting observations'
        )


def assert_case_downloads(stem, code, root):
    """Require the case project or every declared asset to reach its model consumer."""
    paths = load_paths(code)
    if stem in {CERIA_ROUND_ROBIN, CERIA_ROUND_ROBIN_SAMPLE}:
        assert not paths, 'Each Ceria tutorial builds its project from the declared inputs'
        _assert_ceria_downloads(stem, code)
        return
    if stem == HEXAFERRITE:
        assert paths == ['hexaferrite_superhrpd'], (
            'The prepared lesson loads the project folder named in the released archive'
        )
        return
    if paths:
        assert paths == [f'../cli/{stem}/project'], 'The tutorial loads its own project download'
        return
    project = root / 'docs/user/cli' / stem / 'project'
    assert project.is_dir(), 'A model-building tutorial must identify a real declared case'
    required = set()
    packed = experiment_blocks.packed_experiment(project, root=root)
    for path in (project / 'experiments').glob('*.edi'):
        data = path.read_bytes()
        blocks = experiment_blocks.unpack(data) if path == packed else {path.stem: data}
        # A template that links its scan holds no points; the tutorial loads its case's data file.
        linked = f'\n_data_source.collection_id {stem}-scan-files\n'.encode()
        required.update(
            f'{stem}-{name}-data'
            for name, block in blocks.items()
            if b'_data.intensity_meas' in block
            or b'_refln.intensity_meas' in block
            or linked in block
        )
    if stem == CEB6:
        # The difference pattern fits the magnetic child. The CLI project also houses its parent.
        required.add(CEB6 + '-ceb6_55_360')
    elif stem != 'pd-neut-cwl_lbco-hrpt':
        required.update(stem + '-' + path.stem for path in (project / 'structures').glob('*.edi'))
    analysis = project / 'analysis/analysis.edi'
    if analysis.is_file() and re.search(
        r'(?m)^_sequential_fit\.data_dir\s+\S+', analysis.read_text()
    ):
        required.add(stem + '-scan')
    assert set(assets(code)) == required, (
        'Every declared model/data asset must be downloaded and consumed'
    )
