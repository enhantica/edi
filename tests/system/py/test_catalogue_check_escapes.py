"""Exercise damaged forms and coordinated edits through the real catalogue check."""

import errno
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from textwrap import indent

import pytest
import yaml

from tests.fixtures.example_catalogue.current_selection import (
    current_app_ids,
    public_case_ids,
    tutorial_case_ids,
)
from tests.integration.py.test_example_catalogue import SELECTED, page_cases, selected

ROOT = Path(__file__).resolve().parents[3]
CHECKER = 'tools/checks/example_catalogue.py'
SPECIMEN = 'pd-neut-cwl_lbco-hrpt'
LOAD_SPECIMEN = 'pd-neut-cwl_lamn-3t2'


def replace(path, text):
    temporary = path.with_name(path.name + '.replacement')
    temporary.write_text(text)
    temporary.replace(path)


def write_json(path, value):
    replace(path, json.dumps(value, indent=2) + '\n')


def copy_fixture(source, destination):
    try:
        os.link(source, destination)
    except OSError as error:
        if error.errno != errno.EXDEV:
            raise
        shutil.copyfile(source, destination)


def clone(tmp_path):
    assert (ROOT / CHECKER).is_file(), 'The catalogue needs its executable consistency check'
    # The check also reads the lesson records, for the cases Python lessons prepare.
    folders = ['docs/user/cli', 'docs/user/tutorials', 'docs/user/lessons/records', 'app/examples']
    for name in [*folders, 'tools']:
        shutil.copytree(ROOT / name, tmp_path / name, copy_function=copy_fixture)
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
def test_check_refuses_each_broken_catalogue_form(tmp_path, damage):  # noqa: PLR0912, PLR0914 - damage matrix
    root = clone(tmp_path)
    baseline = check(root)
    assert baseline.returncode == 0, 'The intact catalogue must pass before each damage control'
    case = LOAD_SPECIMEN if damage in {'wrong-load', 'notebook-disagrees'} else SPECIMEN
    tutorial = root / f'docs/user/tutorials/{case}.py'
    notebook = tutorial.with_suffix('.ipynb')
    case_dir = root / 'docs/user/cli' / case
    registry = root / 'docs/user/cli/projects.yml'
    exclusions = root / 'docs/user/tutorials/execution-exclusions.yml'
    if damage == 'missing-source':
        tutorial.unlink()
    elif damage == 'missing-notebook':
        notebook.unlink()
    elif damage == 'wrong-load':
        replace_download(tutorial, case)
    elif damage == 'notebook-disagrees':
        replace_download(notebook, case)
    elif damage == 'double-load':
        replace(
            tutorial,
            tutorial.read_text() + f"\nedi.Project.load('../cli/{SELECTED[0]}/project')\n",
        )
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


def replace_download(path, case):
    text = path.read_text()
    original = f"edi.download_data('{case}',"
    assert text.count(original) == 1, 'The control targets the one executable download source'
    replace(path, text.replace(original, f"edi.download_data('{SPECIMEN}',"))


def read_selection(root):
    return {
        'registry': selected(root),
        'metadata': list(
            json.loads((root / 'app/examples/metadata.json').read_text())['examples']
        ),
        'cli': page_cases(root / 'docs/user/cli/index.md'),
        'tutorials': page_cases(root / 'docs/user/tutorials/index.md'),
    }


def changed_selection(ids, change, replacement, companion):
    revised = ids.copy()
    position = revised.index(SPECIMEN)
    if change == 'deletion':
        revised.pop(position)
    elif change == 'substitution':
        revised[position] = replacement
    else:
        other = revised.index(companion)
        revised[position], revised[other] = revised[other], revised[position]
    return revised


def change_tutorial_artifacts(root, change, replacement):
    tutorials = root / 'docs/user/tutorials'
    source_page = root / f'docs/user/cli/{SPECIMEN}/index.md'
    if change == 'substitution':
        for suffix in ['.py', '.ipynb']:
            source = tutorials / f'{SPECIMEN}{suffix}'
            target = tutorials / f'{replacement}{suffix}'
            replace(target, source.read_text().replace(SPECIMEN, replacement))
        target = root / f'docs/user/cli/{replacement}/index.md'
        replace(target, source_page.read_text().replace(SPECIMEN, replacement))
        project = target.parent / 'project/project.edi'
        description = '_metadata.description "Cobaltite perovskite, HRPT with linked data"'
        updated, count = re.subn(
            r'(?m)^_metadata\.description .+$', description, project.read_text()
        )
        assert count == 1, 'The substitute has one description for the app metadata generator'
        replace(project, updated)
    source_page.rename(source_page.with_name('README.md'))
    for suffix in ['.py', '.ipynb']:
        (tutorials / f'{SPECIMEN}{suffix}').unlink()
    exclusions = tutorials / 'execution-exclusions.yml'
    excluded = yaml.safe_load(exclusions.read_text())
    for entry in list(excluded['excluded']):
        if entry['notebook'] != f'{SPECIMEN}.ipynb':
            continue
        if change == 'substitution':
            entry['notebook'] = f'{replacement}.ipynb'
        else:
            excluded['excluded'].remove(entry)
    replace(exclusions, yaml.safe_dump(excluded, sort_keys=False))


@pytest.mark.parametrize('change', ['deletion', 'substitution', 'permutation'])
def test_owner_selection_rejects_coordinated_consumer_changes(tmp_path, change):
    root = clone(tmp_path)
    assert check(root).returncode == 0, 'Coordinated controls require an intact catalogue'
    authority = {
        'registry': public_case_ids(),
        'metadata': current_app_ids(),
        'cli': current_app_ids(),
        'tutorials': tutorial_case_ids(),
    }
    assert read_selection(root) == authority, 'The fixture starts with every declared view intact'
    replacement = 'pd-neut-cwl_lbco-hrpt_web'
    companion = 'pd-neut-cwl_hs-hrpt'
    expected = {
        surface: changed_selection(ids, change, replacement, companion)
        for surface, ids in authority.items()
    }
    registry = root / 'docs/user/cli/projects.yml'
    record = yaml.safe_load(registry.read_text())
    rows = record['projects']
    positions = {row['id']: index for index, row in enumerate(rows)}
    original_position = positions[SPECIMEN]
    if change == 'deletion':
        rows[original_position].pop('user-facing')
    elif change == 'substitution':
        other = positions[replacement]
        rows[original_position].pop('user-facing')
        rows[other]['user-facing'] = True
        rows[original_position], rows[other] = rows[other], rows[original_position]
    else:
        other = positions[companion]
        rows[original_position], rows[other] = rows[other], rows[original_position]
    declarations = yaml.safe_dump(rows, sort_keys=False, allow_unicode=True)
    replace(registry, f'schema: {record["schema"]}\nprojects:\n' + indent(declarations, '  '))

    for surface, page in [
        ('cli', 'docs/user/cli/index.md'),
        ('tutorials', 'docs/user/tutorials/index.md'),
    ]:
        replace(
            root / page,
            '# Examples\n\n'
            + '\n'.join(f'- [{case}]({case}/index.md)' for case in expected[surface])
            + '\n',
        )
    if change != 'permutation':
        change_tutorial_artifacts(root, change, replacement)
    metadata = root / 'app/examples/metadata.json'
    replace(metadata, metadata.read_text())
    generated = subprocess.run(
        [sys.executable, str(root / 'tools/dev/example_metadata.py')],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert generated.returncode == 0, (
        'The mutation must regenerate the real app metadata: ' + generated.stderr
    )
    views = read_selection(root)
    assert views == expected, (
        'The coordinated control must reach every independent selection reader'
    )
    assert all(views[surface] != ids for surface, ids in authority.items()), (
        'Agreement between consumers must not hide deletion, substitution or reordering'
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
    index = (tmp_path / 'build/app/examples/index.txt').read_text().splitlines()
    assert index == current_app_ids(), (
        'The built app index must preserve the owner selection and order'
    )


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
def test_check_requires_an_executable_load_in_both_tutorial_forms(tmp_path, damage):
    root = clone(tmp_path)
    assert check(root).returncode == 0, 'The actual catalogue must pass before inert-load damage'
    case = LOAD_SPECIMEN
    tutorial = root / f'docs/user/tutorials/{case}.py'
    notebook = tutorial.with_suffix('.ipynb')
    line = next(
        line for line in tutorial.read_text().splitlines() if 'project = edi.Project.load(' in line
    )
    variants = {
        'comment': '# ' + line,
        'string': repr(line),
        'dead-branch': 'if False:\n    ' + line,
        'uninvoked-function': 'def never_called():\n    ' + line,
        'uninvoked-lambda': 'loader = lambda: ' + line.split(' = ', 1)[1],
        'extra-nonliteral': line + '\nother = edi.Project.load(project_path)',
    }
    load = line.split(' = ', 1)[1]
    wrong = f"edi.Project.load('../cli/{SELECTED[0]}/project')"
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
    replace(tutorial, tutorial.read_text().replace(line, replacement))
    document = json.loads(notebook.read_text())
    changed = False
    for cell in document['cells']:
        if cell['cell_type'] != 'code':
            continue
        code = ''.join(cell['source'])
        if line in code:
            cell['source'] = code.replace(line, replacement).splitlines(keepends=True)
            changed = True
    assert changed, 'The escape must remove the same executable load in both representations'
    write_json(notebook, document)
    result = check(root)
    assert result.returncode != 0, (
        'Tutorials require the fixed project assignment and refuse every other Project.load call'
    )
    assert 'Traceback' not in result.stderr, 'Inert tutorial forms require a normal diagnostic'
