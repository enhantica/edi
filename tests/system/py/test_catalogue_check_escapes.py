"""Exercise damaged forms and coordinated edits through the real catalogue check."""

import errno
import json
import os
import re
import shutil
import subprocess
import sys
from functools import partial
from pathlib import Path

import pytest
import yaml

from tests.fixtures.example_catalogue.current_selection import (
    HO_NI,
    LAMN_3T2,
    current_app_ids,
    public_case_ids,
    tutorial_case_ids,
)
from tests.integration.py.test_example_catalogue import page_cases, selected
from tools.testing.second_names import second_names

pytestmark = pytest.mark.live_examples(
    'The release checker and packaging must refuse corrupted published catalogue data.'
)

ROOT = Path(__file__).resolve().parents[3]
CHECKER = 'tools/checks/example_catalogue.py'
SPECIMEN = 'pd-neut-cwl_lbco-hrpt'
PROJECT_LOADER = 'project = edi.Project.load(project_path)'


def replace(path, text):
    temporary = path.with_name(path.name + '.replacement')
    temporary.write_text(text)
    temporary.replace(path)


def write_json(path, value):
    replace(path, json.dumps(value, indent=2) + '\n')


def copy_fixture(source, destination, link):
    try:
        link(source, destination)
    except OSError as error:
        if error.errno != errno.EXDEV:
            raise
        if os.name == 'nt':
            shutil.copyfile(source, destination)
        else:
            Path(destination).symlink_to(source)


@pytest.fixture
def clone(tmp_path):
    with second_names() as link:
        yield copy_catalogue(tmp_path, partial(copy_fixture, link=link))


def copy_catalogue(tmp_path, copy):
    assert (ROOT / CHECKER).is_file(), 'The catalogue needs its executable consistency check'
    # The check also reads the lesson records, for the cases Python lessons prepare.
    folders = ['docs/user/cli', 'docs/user/tutorials', 'docs/user/lessons/records', 'app/examples']
    for name in folders:
        shutil.copytree(ROOT / name, tmp_path / name, copy_function=copy)
    shutil.copytree(ROOT / 'tools', tmp_path / 'tools')
    for name in ['app/CMakeLists.txt', 'mkdocs.yml', 'pixi.toml']:
        target = tmp_path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, target)
    return tmp_path


def check(root):
    return subprocess.run(
        [sys.executable, str(root / CHECKER), '--check'],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )


def change_source_load(tutorial, line, replacement):
    source = tutorial.read_text()
    assert source.splitlines().count(line) == 1, 'The witness must contain one executable load'
    replace(tutorial, source.replace(line, replacement))


def damage_downloaded_load(root, *, notebook):
    replacement = f"project = edi.Project.load('{SPECIMEN}')"
    for case in (HO_NI, LAMN_3T2):
        tutorial = root / f'docs/user/tutorials/{case}.py'
        if notebook:
            change_notebook_load(tutorial.with_suffix('.ipynb'), PROJECT_LOADER, replacement)
        else:
            change_source_load(tutorial, PROJECT_LOADER, replacement)


@pytest.mark.parametrize(
    'damage',
    [
        'missing-source',
        'missing-notebook',
        'wrong-load',
        'notebook-disagrees',
        'double-load',
        'wrong-project-name',
        'missing-page',
        'missing-provenance',
        'unknown-tutorial',
        'missing-exclusion',
        'unknown-exclusion',
        'yaml-capital-boolean',
        'yaml-extra-indent',
        'unlisted-dataset',
    ],
)
def test_check_refuses_each_broken_catalogue_form(clone, damage):  # noqa: PLR0912, PLR0914 - damage matrix
    root = clone
    baseline = check(root)
    assert baseline.returncode == 0, 'The intact catalogue must pass before each damage control'
    case = HO_NI if damage in {'wrong-load', 'notebook-disagrees', 'double-load'} else SPECIMEN
    tutorial = root / f'docs/user/tutorials/{case}.py'
    notebook = tutorial.with_suffix('.ipynb')
    case_dir = root / 'docs/user/cli' / case
    registry = root / 'docs/user/cli/projects.yml'
    exclusions = root / 'docs/user/tutorials/execution-exclusions.yml'
    if damage == 'missing-source':
        tutorial.unlink()
    elif damage == 'missing-notebook':
        notebook.unlink()
    elif damage in {'wrong-load', 'notebook-disagrees'}:
        damage_downloaded_load(root, notebook=damage == 'notebook-disagrees')
    elif damage == 'double-load':
        change_source_load(tutorial, PROJECT_LOADER, f'{PROJECT_LOADER}\n{PROJECT_LOADER}')
    elif damage == 'wrong-project-name':
        path = case_dir / 'project/project.edi'
        replace(path, path.read_text().replace(case, 'pd-neut-tof_unknown'))
    elif damage == 'missing-page':
        (case_dir / 'index.md').unlink()
    elif damage == 'missing-provenance':
        (case_dir / 'PROVENANCE.md').unlink()
    elif damage == 'unknown-tutorial':
        shutil.copyfile(tutorial, tutorial.with_name('pd-neut-tof_unknown.py'))
    elif damage in {'missing-exclusion', 'unknown-exclusion'}:
        record = yaml.safe_load(exclusions.read_text())
        if damage == 'missing-exclusion':
            record['excluded'] = [
                row for row in record['excluded'] if row['notebook'] != f'{case}.ipynb'
            ]
        else:
            record['excluded'].append({
                'notebook': 'pd-neut-tof_unknown.ipynb',
                'unblocked_by': 'tutorial-runner',
            })
        replace(exclusions, yaml.safe_dump(record, sort_keys=False))
    elif damage == 'yaml-capital-boolean':
        replace(
            registry, registry.read_text().replace('user-facing: true', 'user-facing: True', 1)
        )
    elif damage == 'yaml-extra-indent':
        text = registry.read_text()
        start = text.index(f'  - id: {case}\n')
        end = text.find('\n  - id:', start + 1)
        block = text[start:end].replace('\n    ', '\n     ')
        replace(registry, text[:start] + block + text[end:])
    else:
        data = case_dir / 'data'
        data.mkdir(exist_ok=True)
        (data / 'unlisted.dat').write_text('1 2 3\n')
    result = check(root)
    assert result.returncode != 0, 'Every damaged form must be refused by the executable check'
    assert 'Traceback' not in result.stderr, 'Invalid catalogue input must produce a diagnostic'
    if damage in {'wrong-load', 'notebook-disagrees'}:
        assert_downloaded_diagnostic(result, damage)


def assert_downloaded_diagnostic(result, damage):
    form = 'tutorial' if damage == 'wrong-load' else 'notebook'
    for affected in (HO_NI, LAMN_3T2):
        assert f'{affected}: its {form} may load only' in result.stderr, result.stderr


def read_selection(root):
    return {
        'registry': selected(root),
        'metadata': list(
            json.loads((root / 'app/examples/metadata.json').read_text())['examples']
        ),
        'cli': page_cases(root / 'docs/user/cli/index.md'),
        'tutorials': page_cases(root / 'docs/user/tutorials/index.md'),
    }


def changed_order(cases, change, original, replacement):
    cases = list(cases)
    if change == 'deletion':
        cases.remove(original)
    elif change == 'substitution':
        cases[cases.index(original)] = replacement
    else:
        first, second = cases.index(original), cases.index(replacement)
        cases[first], cases[second] = cases[second], cases[first]
    return cases


def change_registry(registry, change, original, replacement):
    preamble, *blocks = re.split(r'(?m)(?=^  - id: )', registry.read_text())
    ids = [block.splitlines()[0].removeprefix('  - id: ') for block in blocks]
    before = ids.index(original)
    after = ids.index(replacement)
    if change == 'permutation':
        blocks[before], blocks[after] = blocks[after], blocks[before]
    else:
        assert blocks[before].count('    user-facing: true\n') == 1
        blocks[before] = blocks[before].replace(
            '    user-facing: true\n', '    user-facing: false\n'
        )
        if change == 'substitution':
            block = blocks.pop(after)
            name, rest = block.split('\n', 1)
            assert '    user-facing:' not in rest
            blocks.insert(
                ids.index(original) - (after < before), name + '\n    user-facing: true\n' + rest
            )
    replace(registry, preamble + ''.join(blocks))


def change_tutorial_files(root, change, original, replacement):
    tutorials = root / 'docs/user/tutorials'
    source_page = root / f'docs/user/cli/{original}/index.md'
    if change == 'substitution':
        project = root / f'docs/user/cli/{replacement}/project/project.edi'
        text, count = re.subn(
            r'(?m)^_metadata\.description .+$',
            '_metadata.description "LaB6 powder on Echidna"',
            project.read_text(),
        )
        assert count == 1, 'The substitute needs a description that fits the app index'
        replace(project, text)
        for suffix in ['.py', '.ipynb']:
            source = tutorials / f'{original}{suffix}'
            target = tutorials / f'{replacement}{suffix}'
            replace(target, source.read_text().replace(original, replacement))
        target = root / f'docs/user/cli/{replacement}/index.md'
        replace(target, source_page.read_text().replace(original, replacement))
    source_page.rename(source_page.with_name('README.md'))
    for suffix in ['.py', '.ipynb']:
        (tutorials / f'{original}{suffix}').unlink()
    exclusions = tutorials / 'execution-exclusions.yml'
    excluded = yaml.safe_load(exclusions.read_text())
    rows = excluded['excluded']
    removed = next(row for row in rows if row['notebook'] == f'{original}.ipynb')
    if change == 'deletion':
        rows.remove(removed)
    else:
        removed['notebook'] = f'{replacement}.ipynb'
    replace(exclusions, yaml.safe_dump(excluded, sort_keys=False))


@pytest.mark.parametrize('change', ['deletion', 'substitution', 'permutation'])
def test_owner_selection_rejects_coordinated_consumer_changes(clone, change):
    root = clone
    assert check(root).returncode == 0, 'Coordinated controls require an intact catalogue'
    original = SPECIMEN
    replacement = (
        'pd-neut-cwl_cosio-d20_2k'
        if change == 'permutation'
        else 'pd-neut-cwl_lab6-11b-echidna_basic'
    )
    owner = {
        'registry': public_case_ids(),
        'metadata': current_app_ids(),
        'cli': current_app_ids(),
        'tutorials': tutorial_case_ids(),
    }
    assert read_selection(root) == owner, (
        'The intact catalogue must match the independent selection'
    )
    expected = {
        surface: changed_order(cases, change, original, replacement)
        for surface, cases in owner.items()
    }
    registry = root / 'docs/user/cli/projects.yml'
    change_registry(registry, change, original, replacement)
    for surface, page in [
        ('cli', 'docs/user/cli/index.md'),
        ('tutorials', 'docs/user/tutorials/index.md'),
    ]:
        path = root / page
        replace(
            path,
            '# Examples\n\n'
            + '\n'.join(f'- [{case}]({case}/index.md)' for case in expected[surface])
            + '\n',
        )
    if change != 'permutation':
        change_tutorial_files(root, change, original, replacement)
    generated = subprocess.run(
        [
            sys.executable,
            '-c',
            (
                'import json; from tools.dev.example_metadata import generate; '
                'print(json.dumps(generate()))'
            ),
        ],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
        timeout=30,
    )
    assert generated.returncode == 0, (
        'The coordinated control regenerates metadata from the actual production reader: '
        + generated.stderr
    )
    write_json(root / 'app/examples/metadata.json', json.loads(generated.stdout))
    views = read_selection(root)
    assert views == expected, 'The same mutation reaches each independently observed consumer'
    assert all(views[name] != original_order for name, original_order in owner.items()), (
        'Agreement between consumers cannot hide deletion, substitution or permutation'
    )


def test_actual_cmake_configuration_emits_the_owner_selected_index(tmp_path):
    source = (ROOT / 'app/CMakeLists.txt').read_text()
    block = source[source.index('set(_cli ${PROJECT_SOURCE_DIR}/docs/user/cli)') :]
    end = (
        'file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/examples/index.txt '
        'CONTENT "${_index}\\n")'
    )
    assert end in block, 'The app must materialize the example index during CMake configuration'
    block = block[: block.index(end) + len(end)]
    (tmp_path / 'app').mkdir()
    (tmp_path / 'app/examples').symlink_to(ROOT / 'app/examples', target_is_directory=True)
    (tmp_path / 'docs').symlink_to(ROOT / 'docs', target_is_directory=True)
    (tmp_path / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.22)\nproject(Catalogue NONE)\n'
        'function(qt_add_resources)\nendfunction()\nadd_subdirectory(app)\n'
    )
    (tmp_path / 'app/CMakeLists.txt').write_text(block)
    result = subprocess.run(
        ['cmake', '-S', str(tmp_path), '-B', str(tmp_path / 'build')],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert result.returncode == 0, 'The actual example bundle configuration must succeed'
    assert (
        tmp_path / 'build/app/examples/index.txt'
    ).read_text().splitlines() == current_app_ids(), (
        'The built app index must preserve the owner selection and order'
    )


def prepared_load_control(root):
    case = 'prepared-load-control'
    tutorial = root / f'docs/user/tutorials/{case}.py'
    notebook = tutorial.with_suffix('.ipynb')
    line = "project = edi.Project.load('prepared-project')"
    tutorial.write_text(line + '\n')
    write_json(notebook, {'cells': [{'cell_type': 'code', 'source': [line + '\n']}]})
    exclusions = root / 'docs/user/tutorials/execution-exclusions.yml'
    declared = yaml.safe_load(exclusions.read_text())
    declared['excluded'].append({'notebook': f'{case}.ipynb', 'unblocked_by': 'tutorial-runner'})
    replace(exclusions, yaml.safe_dump(declared, sort_keys=False))
    record = root / 'docs/user/lessons/records/prepared-load-control.yml'
    record.write_text(
        yaml.safe_dump({
            'interfaces': ['python'],
            'start': {'prepared': 'prepared-project', 'cases': [{'case': case}]},
        })
    )
    control = check(root)
    assert control.returncode == 0, (
        'The complete prepared project is accepted in both tutorial forms: ' + control.stderr
    )
    return case, tutorial, notebook, line


@pytest.mark.parametrize(
    'damage',
    [
        'comment',
        'string',
        'dead-branch',
        'uninvoked-function',
        'uninvoked-lambda',
        'extra-nonliteral',
        'comparison',
        'slice-call',
        'slice-literal',
        'comprehension-call',
        'assignment-target',
        'annotated',
        'expression',
        'chained-target',
        'other-target',
        'bare-project',
    ],
)
def test_check_requires_an_executable_load_in_both_tutorial_forms(clone, damage):
    root = clone
    assert check(root).returncode == 0, 'The actual catalogue must pass before inert-load damage'
    prepared = prepared_load_control(root)
    assert_damaged_load(root, damage, *prepared, 'must open the prepared project')
    if damage in {
        'extra-nonliteral',
        'slice-call',
        'slice-literal',
        'comprehension-call',
        'assignment-target',
    }:
        tutorial = root / f'docs/user/tutorials/{HO_NI}.py'
        downloaded = (HO_NI, tutorial, tutorial.with_suffix('.ipynb'), PROJECT_LOADER)
        assert_damaged_load(root, damage, *downloaded, 'may load only')


def assert_damaged_load(root, damage, case, tutorial, notebook, line, diagnostic):
    variants = {
        'comment': '# ' + line,
        'string': repr(line),
        'dead-branch': 'if False:\n    ' + line,
        'uninvoked-function': 'def never_called():\n    ' + line,
        'uninvoked-lambda': 'loader = lambda: ' + line.split(' = ', 1)[1],
        'extra-nonliteral': line + '\nother = edi.Project.load(project_path)',
    }
    load = line.split(' = ', 1)[1]
    wrong = f"edi.Project.load('../cli/{SPECIMEN}/project')"
    variants.update({
        'comparison': 'project = 1 > 2 > ' + load,
        'slice-call': line + '\nextra = [0][(edi.Project.load(other_path), 0)[1]:]',
        'slice-literal': line + f'\nextra = [0][({wrong}, 0)[1]:]',
        'comprehension-call': line + '\nextra = [x for x in edi.Project.load(other_path)]',
        'assignment-target': line + '\nextra[edi.Project.load(other_path)] = 0',
        'annotated': 'project: object = ' + load,
        'expression': load,
        'chained-target': 'project = other = ' + load,
        'other-target': 'other = ' + load,
        'bare-project': line.replace('edi.Project.load', 'Project.load'),
    })
    replacement = variants[damage]
    change_source_load(tutorial, line, replacement)
    change_notebook_load(notebook, line, replacement)
    result = check(root)
    assert result.returncode != 0, (
        'Tutorials require the fixed project assignment and refuse every other Project.load call'
    )
    for form in ('tutorial', 'notebook'):
        assert f'{case}: its {form} {diagnostic}' in result.stderr, result.stderr
    assert 'Traceback' not in result.stderr, 'Inert tutorial forms require a normal diagnostic'


def change_notebook_load(notebook, line, replacement):
    document = json.loads(notebook.read_text())
    changed = 0
    for cell in document['cells']:
        if cell['cell_type'] != 'code':
            continue
        code = ''.join(cell['source'])
        if line in code.splitlines():
            cell['source'] = code.replace(line, replacement).splitlines(keepends=True)
            changed += code.splitlines().count(line)
    assert changed == 1, 'The notebook witness must change exactly one executable load'
    write_json(notebook, document)
