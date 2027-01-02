"""Projects that released versions saved still open, with the release's own numbers.

Each folder of `tests/fixtures/released_projects` is the output of one published wheel, and its
`expected.json` names the version, the command and what that version itself read and calculated.
"""

import argparse
import csv
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import gemmi
import pytest
from edi.__main__ import build_parser

from tests.fixtures.released_projects.generate import (
    EXAMPLES,
    NAME,
    NUMBER,
    PARENTS,
    facts,
    free_parameters,
    project_files,
    tied_parameters,
)

RELEASES = Path(__file__).resolve().parents[2] / 'fixtures/released_projects'
EXPECTED = {
    path.parent.name: json.loads(path.read_text()) for path in RELEASES.glob('*/expected.json')
}
# The free strain coefficient, in FullProf's unit then and in 1/A^4 now, 4e-12 times it (ADR-0129).
CONVERTED = {1656.18: 6.62472e-9}
RENAMED = {'asym_fcj_1': 'asym_fcj_sl', 'asym_fcj_2': 'asym_fcj_dl'}
# A B tied to a U opens, but nothing is calculated, fitted or saved before its repair (ADR-0024).
UNREPAIRED = [
    (version, 'mixed_displacements')
    for version in sorted(EXPECTED)
    if 'mixed_displacements' in EXPECTED[version]['projects']
]
FITTED = [
    (version, name)
    for version in sorted(EXPECTED)
    for name, record in EXPECTED[version]['projects'].items()
    if 'start' in record
]
SCANS = [
    (version, name)
    for version in sorted(EXPECTED)
    for name in ('scan', 'fitted_scan', 'fitted_parametric')
    if name in EXPECTED[version]['projects']
]
PROJECTS = [
    (version, name)
    for version in sorted(EXPECTED)
    for name in EXPECTED[version]['projects']
    if (version, name) not in UNREPAIRED
]
MARKS = {"'?'", '"?"', "'.'", '"."'}


def copied(version, name, folder):
    return Path(shutil.copytree(RELEASES / version / name, folder / name))


def same_facts(project, version, name):
    expected = EXPECTED[version]['projects'][name]
    found = facts(project)
    assert found['structures'] == expected['structures'], (
        f'The project of {version} opens with every structure it was saved with'
    )
    assert found['datasets'].keys() == expected['datasets'].keys(), (
        f'The project of {version} opens with every dataset it was saved with'
    )
    for dataset, numbers in expected['datasets'].items():
        assert found['datasets'][dataset]['points'] == numbers['points'], (
            f'{dataset} keeps the points that {version} compared with its calculation'
        )
        assert found['datasets'][dataset]['chi_square'] == pytest.approx(
            numbers['chi_square'], rel=1e-6
        ), f'{dataset} has the chi-square that {version} itself calculated'
    if 'free' in expected:
        for which, now in (
            ('free', free_parameters(project)),
            ('tied', tied_parameters(project)),
        ):
            then = [
                [RENAMED.get(name, name), CONVERTED.get(value, value), su]
                for name, value, su in expected[which]
            ]
            if which == 'tied':  # worked out again at the open, so its last bit may differ
                then = [[name, pytest.approx(value, rel=1e-14), su] for name, value, su in then]
            assert now == then, (
                f'Every {which} parameter has the value and uncertainty {version} gave it'
            )


def parent_tokens(folder):
    """Return the two parent items of each structure as gemmi finds them."""
    return {
        path.stem: [
            token
            for item in (NAME, NUMBER)
            for token in gemmi.cif.read_file(str(path)).sole_block().find_values(item)
        ]
        for path in sorted((folder / 'structures').glob('*.edi'))
    }


def test_project_left_out_of_the_calculated_ones_is_one_the_held_cases_run():
    name = 'mixed_displacements'
    release = RELEASES / '26.21' / name
    saved = {path.relative_to(release).as_posix(): text for path, text in files(release).items()}
    assert saved and saved.items() <= project_files(name).items(), (
        'The cases of a project that waits for its repair run on the files this release saved'
    )


def test_every_listed_release_has_its_projects():
    assert set(EXPECTED) == {
        '2026.11.14',
        '2026.11.31',
        *('26.17', '26.18.2', '26.19', '26.20', '26.20.2', '26.21'),
    }, 'A release keeps its projects here once it has them'
    for version, record in EXPECTED.items():
        assert record['version'] == version and version in record['command'], (
            'Every set of projects names the version and the command that wrote it'
        )
        assert EXAMPLES.get(version, {}).keys() <= record['projects'].keys(), (
            'The examples chosen for a version are in its set'
        )


@pytest.mark.parametrize(('version', 'name'), PROJECTS)
def test_project_of_a_release_opens_and_calculates_the_same(version, name, tmp_path):
    released = copied(version, name, tmp_path)
    same_facts(edi.Project.load(str(released)), version, name)


@pytest.mark.parametrize(('version', 'name'), PROJECTS)
def test_project_of_a_release_is_the_same_after_a_save(version, name, tmp_path):
    saved = tmp_path / 'saved'
    edi.Project.load(str(copied(version, name, tmp_path))).save_as(str(saved))
    same_facts(edi.Project.load(str(saved)), version, name)


@pytest.mark.parametrize(('version', 'name'), FITTED)
def test_undo_of_a_released_fit_gives_its_start_back(version, name, tmp_path):
    project = edi.Project.load(str(copied(version, name, tmp_path)))
    project._undo_fit()
    found = [row for row in free_parameters(project) if row[0] != 'f_squared']
    expected = EXPECTED[version]['projects'][name]['start']
    # A release writes six digits of a value, and no file keeps an uncertainty of the start.
    assert [row[:2] for row in found] == [
        [parameter, pytest.approx(value, rel=5e-6, abs=0)] for parameter, value, _ in expected
    ], f'Undo gives every free parameter the value from before the fit of {version}'


def fit_result(folder):
    """Return the numbers of the saved fit: its own, each bank's and each parameter's."""
    text = (folder / 'analysis/analysis.edi').read_text()
    block = gemmi.cif.read_string('data_analysis\n' + text).sole_block()
    single = {
        item.pair[0]: item.pair[1]
        for item in block
        if item.pair and item.pair[0].startswith('_fit_result.')
    }
    loops = {
        tag: list(block.find_values(tag))
        for item in block
        if item.loop
        for tag in item.loop.tags
        if tag.startswith('_fit_result')
    }
    return single | loops


@pytest.mark.parametrize(('version', 'name'), FITTED)
def test_result_of_a_released_fit_is_kept_by_a_save(version, name, tmp_path):
    released = copied(version, name, tmp_path)
    saved = tmp_path / 'saved'
    edi.Project.load(str(released)).save_as(str(saved))
    before, after = fit_result(released), fit_result(saved)
    assert before or name == 'fitted_scan', f'{version} saved the result of its fit'
    assert {tag: after.get(tag) for tag in before} == before, (
        f'The result of the fit keeps every number {version} wrote'
    )


def column(folder, part, tag):
    """Return the values of one item in the files of a part, read line by line."""
    values = []
    for path in sorted((folder / part).glob('*.edi')):
        names = []
        for line in path.read_text().splitlines():
            if line.startswith('_'):
                names.append(line.strip())
            elif line.strip() and tag in names:
                values.append(line.split()[names.index(tag)])
            if not line.strip() or line == 'loop_':
                names = []
    return values


# Numbers of a release that are right to change with no edit, and the rule that changes them.
CHANGED = {
    # ADR-0114: a phase with extracted intensities has no weight fraction.
    'le_bail': ('experiments', '_linked_structure.weight_fraction'),
    # ADR-0078: a mode of a moment is in Bohr magnetons, no longer divided by its axis.
    'magnetic': ('structures', '_iso_deltamoment_value'),
    # ADR-0129: a strain is a fraction, no longer parts per million.
    'strain_coefficients': ('experiments', '_refln.strain'),
}


@pytest.mark.parametrize('name', CHANGED)
def test_number_that_changes_without_an_edit_is_one_a_decision_names(name, tmp_path):
    released = copied('26.19', name, tmp_path)
    saved = tmp_path / 'saved'
    project = edi.Project.load(str(released))
    project.analysis.calculate()
    project.save_as(str(saved))
    before, after = (column(folder, *CHANGED[name]) for folder in (released, saved))
    assert before and len(before) == len(after), 'The item is in both files, row for row'
    if name == 'le_bail':
        assert (before, after) == (['1.0'], ['.']), 'The fraction of the one phase is left open'
        return
    factors = [1e-6] * len(before)
    if name == 'magnetic':
        lengths = {
            axis: float(value)
            for axis in 'abc'
            for value in re.findall(
                rf'(?m)^_cell\.length_{axis} ([0-9.]+)',
                next((released / 'structures').glob('*.edi')).read_text(),
            )
        }
        axes = column(released, 'structures', '_iso_deltamoment_label')
        factors = [lengths['abc'['xyz'.index(label[-1])]] for label in axes]
    assert [float(value) for value in after] == [
        pytest.approx(float(value) * factor, rel=2e-3, abs=1e-9)
        for value, factor in zip(before, factors, strict=True)
    ], 'Every row is the number of the release times the factor of the decision'


@pytest.mark.parametrize(('version', 'name'), SCANS)
def test_results_of_a_released_scan_are_kept_by_a_save(version, name, tmp_path):
    released = copied(version, name, tmp_path)
    saved = tmp_path / 'saved'
    edi.Project.load(str(released)).save_as(str(saved))

    def results(folder):
        with (folder / 'analysis/results.csv').open(encoding='utf-8', newline='') as stream:
            return list(csv.DictReader(stream))

    before, after = results(released), results(saved)
    assert len(before) == 3, 'The release fitted the three files of the scan'
    for old, new in zip(before, after, strict=True):
        assert {name: new.get(name) for name in old} == old, (
            f'Each row of the scan keeps what {version} wrote'
        )


@pytest.mark.parametrize('version', sorted(EXPECTED))
def test_saves_keep_a_quoted_mark_of_the_parent(version, tmp_path):
    # Before: the marks were read as not given and left out by the save. After: they are text that
    # names no parent, kept by every save (ADR-0016).
    released = copied(version, 'parent_marks', tmp_path)
    before = parent_tokens(released)
    assert {name.split('_', 1)[1] for name in before} == set(PARENTS), (
        'The release saved a structure for each way to give a mark'
    )
    assert all(MARKS & set(tokens) for tokens in before.values()), (
        'Every structure of the release holds a mark in quotes'
    )
    first, second = tmp_path / 'first', tmp_path / 'second'
    edi.Project.load(str(released)).save_as(str(first))
    assert parent_tokens(first) == before, 'The first save keeps every mark in its quotes'
    again = edi.Project.load(str(first))
    for structure in again.structures:
        parent = structure.parent_space_group
        given = [gemmi.cif.as_string(token) for token in before[structure.name]]
        assert [parent['name_h_m_alt'], parent['it_number']] == given, (
            f'{structure.name} gives the marks as the text they are'
        )
    again.save_as(str(second))
    assert parent_tokens(second) == before, 'A save after the second opening keeps them too'


def displacements(folder):
    """Return the kind and value of each atom's displacement as gemmi finds them."""
    block = gemmi.cif.read_file(str(folder / 'structures/phase.edi')).sole_block()
    table = block.find('_atom_site.', ['id', 'adp_type', 'adp_iso'])
    return {row[0]: (row[1], float(row[2].partition('(')[0])) for row in table}


def files(folder):
    return {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()}


def parameters(project):
    """Return the name, value, uncertainty and free box of every parameter, in their order."""
    return [
        (item.name, item.value, item.uncertainty, item.free and not item.user_constrained)
        for item in project.parameters
    ]


def untied(released, folder):
    """Return the parameters of the same files without their constraint, which ties nothing."""
    copy = Path(shutil.copytree(released, folder / 'untied'))
    analysis = copy / 'analysis/analysis.edi'
    text = analysis.read_text()
    tie = 'loop_\n_constraint.id\n_constraint.expression\ntie "b = a"\n'
    assert text.count(tie) == 1, 'The release saved the one constraint'
    analysis.write_text(text.replace(tie, ''))
    return parameters(edi.Project.load(str(copy)))


def fitted_numbers(folder):
    """Return each fitted value with its uncertainty from the release's own table of results."""
    text = (folder / 'analysis/analysis.edi').read_text()  # it has no block name of its own
    block = gemmi.cif.read_string('data_analysis\n' + text).sole_block()
    return sorted(
        tuple(map(float, row))
        for row in block.find('_fit_result_parameter.', ['value', 'uncertainty'])
    )


def held(name, folder):
    """Write a project whose B is tied to a U, with a report saved before, or its untied scan."""
    released = folder / name
    for path, content in project_files(name).items():
        (released / path).parent.mkdir(parents=True, exist_ok=True)
        (released / path).write_bytes(content)
    return released


@pytest.mark.parametrize('name', ['mixed_displacements', 'another_number'])
def test_project_with_a_b_tied_to_a_u_opens_and_waits_for_its_repair(name, tmp_path):
    released = held(name, tmp_path)
    before = files(released)
    given = displacements(released)
    assert given == {
        'A': ('Biso', 1.54),
        'B': ('Uiso', 0.77 if name == 'another_number' else 1.54),
    }, 'The files hold a B and a U that their constraint ties'
    with pytest.warns(UserWarning, match="constraint 'tie' mixes"):
        project = edi.Project.load(str(released))
    opened = parameters(project)

    def boxes_but_b(rows):
        # The box of B belongs to its tie, so it is not asked of the files without one.
        b = [index for index, row in enumerate(rows) if row[0] == 'adp_iso'][1]
        return [row[:3] if index == b else row for index, row in enumerate(rows)]

    assert boxes_but_b(opened) == boxes_but_b(untied(released, tmp_path)), (
        'The project opens with every value, uncertainty and free box its files hold'
    )
    free = sorted(row[1:3] for row in boxes_but_b(opened) if row[3:] == (True,))
    assert free == fitted_numbers(released), (
        'The free parameters are those the release fitted, with its values and uncertainties'
    )
    saved = tmp_path / 'saved'
    for what, act in (
        ('calculate', project.analysis.calculate),
        ('fit', project.analysis.fit),
        ('save in place', project.save),
        ('save as', lambda: project.save_as(str(saved))),
        ('undo', project._undo_fit),
        ('save the report', project.report.save),
        ('save the page', project.report.save_html),
        ('save a page inside', lambda: project.report.save_html(str(released / 'page.html'))),
    ):
        with pytest.raises(ValueError, match="constraint 'tie' mixes"):
            act()
        assert parameters(project) == opened, f'The refusal to {what} changes no parameter'
        assert files(released) == before, f'The refusal to {what} leaves every byte of the project'
    assert not saved.exists(), 'Nothing is written before the repair'
    outside = tmp_path / 'page.html'
    project.report.save_html(str(outside))
    assert '</html>' in outside.read_text(encoding='utf-8'), 'A page outside the project is saved'
    assert files(released) == before, 'The page outside leaves every byte of the project'


@pytest.mark.parametrize(('version', 'name'), UNREPAIRED)
def test_b_tied_to_a_u_by_any_release_opens_and_waits_for_its_repair(version, name, tmp_path):
    released = copied(version, name, tmp_path)
    before = files(released)
    with pytest.warns(UserWarning, match="constraint 'tie' mixes"):
        project = edi.Project.load(str(released))
    assert [row[:3] for row in parameters(project)] == [
        row[:3] for row in untied(released, tmp_path)
    ], f'The project of {version} opens with every value and uncertainty its files hold'
    saved = tmp_path / 'saved'
    for act in (project.analysis.calculate, project.save, lambda: project.save_as(str(saved))):
        with pytest.raises(ValueError, match="constraint 'tie' mixes"):
            act()
    assert files(released) == before and not saved.exists(), (
        f'Nothing of the project of {version} is written before the repair'
    )


@pytest.mark.skipif(sys.platform == 'win32', reason='Windows links only for an administrator')
@pytest.mark.parametrize('linked', ['reports', 'reports/small.html'])
def test_page_of_a_project_with_a_b_tied_to_a_u_is_not_saved_over_a_link(linked, tmp_path):
    released = held('mixed_displacements', tmp_path)
    beside = tmp_path / 'beside' / Path(linked).name
    beside.parent.mkdir()
    (released / linked).rename(beside)
    (released / linked).symlink_to(beside, target_is_directory=beside.is_dir())
    before, behind = files(released), files(beside.parent)
    with pytest.warns(UserWarning, match="constraint 'tie' mixes"):
        project = edi.Project.load(str(released))
    with pytest.raises(ValueError, match="constraint 'tie' mixes"):
        project.report.save_html()
    assert (released / linked).is_symlink() and (released / linked).readlink() == beside, (
        'The link of the project stays'
    )
    assert files(beside.parent) == behind, 'The report behind the link keeps its bytes'
    assert files(released) == before, 'The project keeps its files'


@pytest.mark.parametrize('repair', ['switch-off', 'same-kind'])
def test_project_with_a_b_tied_to_a_u_works_again_once_repaired(repair, tmp_path):
    released = held('another_number', tmp_path)
    with pytest.warns(UserWarning, match="constraint 'tie' mixes"):
        project = edi.Project.load(str(released))
    if repair == 'switch-off':
        project.analysis.constraints['tie'].enabled = False
        expected = displacements(released)
    else:
        project.structure.atom_sites['B'].adp_type = 'Biso'
        expected = {'A': ('Biso', 1.54), 'B': ('Biso', 1.54)}  # both a B now, so b = a holds
    saved = tmp_path / 'saved'
    project.analysis.calculate()
    project.save_as(str(saved))
    assert displacements(saved) == expected, 'The repaired project is calculated and saved'


@pytest.mark.parametrize(
    'command',
    ['fit', 'calc', 'undo', 'report', pytest.param('report --output', id='report-output')],
)
def test_command_on_a_project_with_a_b_tied_to_a_u_leaves_it_as_it_was(command, tmp_path):
    released = held('mixed_displacements', tmp_path)
    before = files(released)
    command, *output = command.split()
    page = [*output, str(released / 'reports/small.html')] if output else []
    run = subprocess.run(
        [sys.executable, '-m', 'edi', command, str(released), *page],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert run.returncode != 0, f'The command {command} refuses the project before its repair'
    assert files(released) == before, f'The command {command} leaves every byte of the project'
    assert run.stderr.count("constraint 'tie' mixes") >= 2, (
        'The command warns as it opens the project, and names the constraint again as it refuses'
    )


# The commands of the parser that take a project. A new command has to be given here.
COMMANDS = {
    'fit': 'fit PROJECT',
    'calc': 'calc PROJECT',
    'undo': 'undo PROJECT',
    'report': 'report PROJECT',
    'export': 'export PROJECT -o OUTSIDE',
    'bonds list': 'bonds list PROJECT phase',
    'bonds set': 'bonds set PROJECT phase Fe Fe 1 3',
    'bonds reset': 'bonds reset PROJECT phase Fe Fe',
    'bonds margin': 'bonds margin PROJECT phase 0.3',
    'instrument load': 'instrument load PROJECT bank INSTRUMENT',
    'instrument save': 'instrument save PROJECT bank OUTSIDE',
    'magnetic peaks': 'magnetic peaks PROJECT --parent phase --experiment bank',
    'magnetic find-k': 'magnetic find-k PROJECT --parent phase --experiment bank',
    'magnetic groups': 'magnetic groups PROJECT --parent phase --k 0,0,0',
    'magnetic add': 'magnetic add PROJECT --parent phase --k 0,0,0 --node 0',
}
# Those that may end well on a project that waits for its repair, and why.
ONLY_READ = {
    'export': 'writes the archive, a new file at the path it is given',
    'bonds list': 'prints the rules',
    'instrument save': 'writes the instrument file at the path it is given',
    'magnetic peaks': 'prints the peaks',
    'magnetic find-k': 'prints the ranks',
    'magnetic groups': 'prints the groups',
}
NO_PROJECT = {
    'collection list': 'reads the collection',
    'collection find': 'reads the collection',
    'collection fetch': 'copies an entry of the collection into a folder',
    'list-data': 'reads the collection',
    'download-data': 'copies an entry of the collection into a folder',
    'list-tutorials': 'reads the tutorials',
    'download-tutorial': 'copies a tutorial into a folder',
    'download-all-tutorials': 'copies the tutorials into a folder',
}
SAVING = [command for command in COMMANDS if command not in ONLY_READ]


def parser_commands(parser, words=()):
    """Return every command of the parser, with the action of those that have one."""
    groups = [
        action for action in parser._actions if isinstance(action, argparse._SubParsersAction)
    ]
    if not groups:
        return [' '.join(words)]
    return [
        command
        for group in groups
        for name, child in group.choices.items()
        for command in parser_commands(child, (*words, name))
    ]


def run_command(command, project, folder):
    """Run the command on the project, with a healthy project's instrument file."""
    instrument = folder / 'bank.instprm'
    if 'INSTRUMENT' in COMMANDS[command]:
        healthy = edi.Project.load(str(copied('26.21', 'fitted', folder / 'healthy')))
        healthy.experiments['bank'].save_instrument_file(str(instrument))
    outside = folder / ('outside.zip' if command == 'export' else 'outside.irf')
    places = {'PROJECT': str(project), 'INSTRUMENT': str(instrument), 'OUTSIDE': str(outside)}
    return subprocess.run(
        [sys.executable, '-m', 'edi', *(places.get(w, w) for w in COMMANDS[command].split())],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )


def test_every_command_of_the_parser_is_asked_or_takes_no_project():
    assert sorted(parser_commands(build_parser())) == sorted([*COMMANDS, *NO_PROJECT]), (
        'A new command is added to the cases below, or named as one that takes no project'
    )
    assert ONLY_READ.keys() <= COMMANDS.keys(), 'A command that only reads is run as well'


@pytest.mark.parametrize('command', SAVING, ids=lambda command: command.replace(' ', '-'))
def test_command_saves_a_healthy_project_in_place(command, tmp_path):
    project = copied('26.21', 'fitted', tmp_path)
    before = files(project)
    run = run_command(command, project, tmp_path)
    assert run.returncode == 0 and files(project) != before, (
        f'{command} saves into the project it is given: {run.stderr}'
    )


@pytest.mark.parametrize('command', COMMANDS, ids=lambda command: command.replace(' ', '-'))
def test_no_command_changes_a_project_with_a_b_tied_to_a_u(command, tmp_path):
    released = held('mixed_displacements', tmp_path)
    before = files(released)
    run = run_command(command, released, tmp_path)
    assert files(released) == before, f'{command} leaves every byte of the project'
    assert "constraint 'tie' mixes" in run.stderr, f'{command} names the constraint'
    if command not in ONLY_READ:
        assert run.returncode != 0, f'{command} refuses the project before its repair'


@pytest.mark.parametrize('tied', [False, True], ids=['untied', 'tied'])
def test_scan_is_fitted_in_place_unless_a_b_is_tied_to_a_u(tied, tmp_path):
    scan = held('tied_scan' if tied else 'untied_scan', tmp_path)
    before = files(scan)
    run = run_command('fit', scan, tmp_path)
    if tied:
        assert run.returncode != 0 and "constraint 'tie' mixes" in run.stderr, (
            'The fit of the scan refuses and names the constraint'
        )
        assert files(scan) == before, 'The results of the scan and all else keep every byte'
    else:
        results = scan / 'analysis/results.csv'
        assert run.returncode == 0 and files(scan)[results] != before[results], (
            f'The fit of the scan writes its results into the project: {run.stderr}'
        )


def test_undo_gives_a_shared_width_its_start_back_in_each_dataset(tmp_path):
    source = tmp_path / 'source'
    shutil.copytree(RELEASES / '26.21/fitted_two_phases_shared', source)
    settings = source / 'analysis/analysis.edi'
    text = settings.read_text()
    # As for the shared scales of this fit: the second dataset is named, with its start alone.
    for before, after in (
        (
            'expt_s2.linked_structure.ferrite.scale\n',
            'expt_s2.linked_structure.ferrite.scale\nexpt_s2.instrument_profile.broad_gauss_sigma_1\n',
        ),
        ('expt_n2.broad_gauss_sigma_1 1000 . .\n', ''),
        ('expt_n2.broad_gauss_sigma_1 none\n', ''),
    ):
        assert text.count(before) == 1, 'The released fit names its shared scale and both widths'
        text = text.replace(before, after)
    settings.write_text(text)
    [path] = (source / 'experiments').glob('*.edi')
    width = r'(_instrument_profile\.broad_gauss_sigma_1) \S+'
    text, count = re.subn(width, r'\1 1400(50)', path.read_text())
    assert count == 2, 'Each dataset has the width'
    path.write_text(text)
    project = edi.Project.load(source)
    widths = [item for item in project.parameters if item.name == 'broad_gauss_sigma_1']
    assert [(item.value, item.shared) for item in widths] == [(1400, True)] * 2, (
        'The datasets share one fitted width'
    )
    project._undo_fit()
    assert [item.value for item in widths] == [1000, 1000], (
        'Undo gives the shared width back in both datasets'
    )
