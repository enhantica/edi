"""Identify a literal project path or the generated notebook's adjacent download/load."""

import ast
import re

from tests.fixtures.example_catalogue.current_selection import CERIA_ROUND_ROBIN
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


def _assert_ceria_downloads(code):
    tree = ast.parse(python_syntax(code))
    statements = [ast.unparse(node) for node in tree.body]
    consumers = {
        'annealed': 'project.structures.add_from_edi_path(path)',
        'broadened': 'project.structures.add_from_edi_path(path)',
        'standard': 'project.experiments.add_from_edi_path(path)',
        'sample': """standard = project.experiments['standard']
setup, _, _ = Path(path).read_text(encoding='utf-8').partition('\\nloop_\\n_data.two_theta\\n')""",
        'sample-data': """observations = edi.ExperimentFactory.from_data_path(
    name='sample_observations', data_path=path,
    beam_mode='constant wavelength', radiation_probe='xray').data
sample.data = observations
project.experiments.add(sample)""",
    }
    downloads = [
        ast.unparse(node)
        for node in ast.walk(tree)
        if isinstance(node, ast.Call) and ast.unparse(node.func) == 'edi.download_data'
    ]
    expected = [
        f"edi.download_data('{CERIA_ROUND_ROBIN}-{role}', destination='data')"
        for role in consumers
    ]
    assert sorted(downloads) == sorted(expected), (
        'Ceria downloads both structures, the measured standard, sample setup and observations'
    )
    for (role, consumer), download in zip(consumers.items(), expected, strict=True):
        load = f'path = {download}'
        assert load in statements, f'The {role} download is assigned in the tutorial body'
        start = statements.index(load) + 1
        following = [ast.unparse(node) for node in ast.parse(consumer).body]
        assert statements[start : start + len(following)] == following, (
            f'The downloaded {role} input reaches its own model consumer before path is reused'
        )
    workflow = [
        f'path = {expected[-2]}',
        "standard.save_instrument_file('lemans.irf')",
        'sample = edi.ExperimentFactory.from_cif_str(setup)',
        "sample.load_instrument_file('lemans.irf')",
        f'path = {expected[-1]}',
    ]
    positions = [statements.index(step) for step in workflow if step in statements]
    assert len(positions) == len(workflow) and positions == sorted(positions), (
        'The sample loads its instrument before admitting its first observations'
    )


def assert_case_downloads(stem, code, root):
    """Require the case project or every declared asset to reach its model consumer."""
    paths = load_paths(code)
    if stem == CERIA_ROUND_ROBIN:
        assert not paths, 'The tutorial builds its standard and sample from separate inputs'
        _assert_ceria_downloads(code)
        return
    if paths:
        assert paths == [f'../cli/{stem}/project'], 'The tutorial loads its own project download'
        return
    project = root / 'docs/user/cli' / stem / 'project'
    assert project.is_dir(), 'A model-building tutorial must identify a real declared case'
    required = {
        stem + '-' + path.stem + '-data'
        for path in (project / 'experiments').glob('*.edi')
        if any(
            field in path.read_text()
            for field in ('_data.intensity_meas', '_refln.intensity_meas')
        )
    }
    if stem != 'pd-neut-cwl_lbco-hrpt':
        required.update(stem + '-' + path.stem for path in (project / 'structures').glob('*.edi'))
    analysis = project / 'analysis/analysis.edi'
    if analysis.is_file() and re.search(
        r'(?m)^_sequential_fit\.data_dir\s+\S+', analysis.read_text()
    ):
        required.add(stem + '-scan')
    assert set(assets(code)) == required, (
        'Every declared model/data asset must be downloaded and consumed'
    )
