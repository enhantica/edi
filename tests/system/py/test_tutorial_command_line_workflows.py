"""Run the authored CLI successors of the retired case-page workflows (ADR-0119)."""

import json
import os
import re
import shlex
import sys
from pathlib import Path

import gemmi
import pytest
import yaml

from tests.fixtures.tutorial_cases.contract import ROOT, interfaces_for
from tests.fixtures.tutorial_cases.notebook_fit import environment, local_collection
from tests.integration.py.test_tutorial_empty_project import api
from tests.integration.py.test_tutorial_fit_stages import FITTING
from tools.docs import lesson_cli, lesson_execution, lesson_pages

LBCO = 'pd-neut-cwl_lbco-hrpt'
SCALE_CELL_OFFSET = {
    'hrpt.linked_structure.lbco.scale',
    'hrpt.instrument.calib_twotheta_offset',
    'lbco.cell.length_a',
}
BACKGROUND = SCALE_CELL_OFFSET | {f'hrpt.background.{row}.intensity' for row in range(1, 6)}
PEAK_WIDTHS = BACKGROUND | {
    f'hrpt.instrument_profile.{width}'
    for width in ('broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w', 'broad_lorentz_y')
}
DISPLACEMENTS = PEAK_WIDTHS | {f'lbco.atom_site.{site}.adp_iso' for site in ('La', 'Co', 'O')}
LA_BA_TIE = [('biso_Ba', 'biso_Ba = biso_La')]
# The stories give the inputs of these stages; stated_chi_square reads their results.
LBCO_CHECKPOINTS = {
    '3.3': {
        'step-05': (SCALE_CELL_OFFSET, LA_BA_TIE),
        'step-07': (BACKGROUND, LA_BA_TIE),
        'step-09': (PEAK_WIDTHS, LA_BA_TIE),
        'step-11': (DISPLACEMENTS, LA_BA_TIE),
    },
    '3.5': {
        'step-01': (DISPLACEMENTS | {'lbco.atom_site.Ba.adp_iso'}, []),
        'step-06': (DISPLACEMENTS, LA_BA_TIE),
    },
}
FIT_LBCO = re.compile(r'^([ \t]*python -m edi fit lbco(?:[ \t].*)?)$', re.MULTILINE)


def record_lbco_fits(record, snapshots):
    steps = []
    observed = []
    for step in record['steps']:
        ident = step['id']
        before = shlex.quote(str(snapshots / ident))
        after = shlex.quote(str(snapshots / f'{ident}-result.edi'))
        commands = step.get('cli') or ''
        fits = list(FIT_LBCO.finditer(commands))
        if not fits:
            steps.append(step)
            continue
        assert len(fits) == 1, 'Each LBCO checkpoint captures one actual fit command'
        observed.append(ident)
        match = fits[0]
        witnessed = (
            commands[: match.start()] + f'cp -R lbco {before}\n{match[1]}\n'
            f'cp lbco/analysis/analysis.edi {after}' + commands[match.end() :]
        )
        steps.append({**step, 'cli': witnessed})
    assert observed == list(LBCO_CHECKPOINTS[record['id']]), (
        f'Lesson {record["id"]} executes precisely its authored fit stages in order'
    )
    return {**record, 'steps': steps}


def stated_chi_square(record, step):
    """The reduced chi-square a lesson gives for one step, and one unit of its last digit."""
    callouts = next(row for row in record['steps'] if row['id'] == step)['callouts']
    shown = [f'{row["expectChi2"]:.2f}' for row in callouts if 'expectChi2' in row]
    if not shown:
        # Lesson 3.5 gives its two results in words, before the tie and after it.
        before, after = record['results'][:2]
        found = (
            re.search(r'reduced χ² (\d+\.\d+)', before)
            if step == 'step-01'
            else re.search(r'`_fit_result\.reduced_chi_square (\d+\.\d+)`', after)
        )
        shown = [found[1]] if found else []
    assert len(shown) == 1, f'Lesson {record["id"]} states one reduced chi-square for {step}'
    return float(shown[0]), 10.0 ** -len(shown[0].partition('.')[2])


def read_analysis(path):
    source = path.read_text()
    # Project analysis records can be CIF fragments without a data block header.
    if not source.lstrip().lower().startswith('data_'):
        source = 'data_analysis\n' + source
    return gemmi.cif.read_string(source).sole_block()


def check_lbco_fits(record, snapshots):
    engine = api()
    lesson = record['id']
    for step, (free, constraints) in LBCO_CHECKPOINTS[lesson].items():
        label = f'Lesson {lesson} {step}'
        before = snapshots / step
        project = engine.Project.load(before)
        parameters = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
        actual = {row['unique_name'] for row in parameters['parameters'] if row['free']}
        assert actual == free, f'{label} fits exactly its independently named free parameters'
        analysis = read_analysis(before / 'analysis/analysis.edi')
        ties = [
            tuple(map(gemmi.cif.as_string, row))
            for row in analysis.find('_constraint.', ['id', 'expression'])
        ]
        assert ties == constraints, f'{label} applies exactly its declared constraint equations'
        result = read_analysis(snapshots / f'{step}-result.edi')
        assert result.find_value('_fit_result.success') == 'true', (
            f'{label} saves a successful result from the actual fit'
        )
        assert int(result.find_value('_fit_result.n_free_parameters')) == len(free), (
            f'{label} saves the count from its exact fitted set'
        )
        stated, unit = stated_chi_square(record, step)
        reached = float(result.find_value('_fit_result.reduced_chi_square'))
        assert abs(reached - stated) <= unit * (1 + 1e-9), (
            f'{label} reaches the reduced chi-square the lesson states: {reached} for {stated}'
        )


@pytest.fixture(scope='module')
def cli_successors(tmp_path_factory):
    start = ROOT / 'docs/user/lessons/case-successors.yml'
    successors = yaml.safe_load(start.read_text())['successors']
    _, lessons = lesson_pages.load()
    declarations = lesson_execution.declarations()
    root = tmp_path_factory.mktemp('visible-cli-successors')
    # A lesson is written for today's examples, so it plays on them (ADR-0080).
    collection = local_collection(root / 'collection', fixed=False)
    env = {
        **os.environ,
        'PATH': f'{Path(sys.executable).parent}{os.pathsep}{os.environ.get("PATH", "")}',
        'EDI_COLLECTION': str(collection),
        'OMP_NUM_THREADS': '1',
        'OPENBLAS_NUM_THREADS': '1',
    }
    receipts = {}

    def run_lesson(lesson):
        contract = declarations[lesson]['cli']
        assert contract.get('result') or contract.get('saved_result'), (
            f'The successor has an independent displayed or saved result expectation: {lesson}'
        )
        if lesson not in receipts:
            reasons = []
            record = lessons[lesson]
            snapshots = root / f'{lesson}-fits'
            if lesson in LBCO_CHECKPOINTS:
                snapshots.mkdir()
                record = record_lbco_fits(record, snapshots)
            outcome = lesson_cli.run_lesson(record, root / lesson, env, reasons)
            if outcome[0] and lesson in LBCO_CHECKPOINTS:
                with environment(env):
                    check_lbco_fits(lessons[lesson], snapshots)
            receipts[lesson] = lesson, outcome, reasons
        return receipts[lesson]

    def run(case):
        entry = successors.get(case, {})
        main = entry.get('lesson')
        assert main in lessons and 'cli' in lessons[main]['interfaces'], (
            f'Every retired CLI case reaches the numbered lesson designated for it: {case}'
        )
        if case != LBCO:
            return [run_lesson(main)]
        constraint = entry['fragments']['constrain-la-and-ba']
        assert (main, constraint['lesson'], constraint['step']) == ('3.3', '3.5', 'step-05'), (
            'The LBCO successor map reaches both its staged fit and the authored constraint action'
        )
        return [run_lesson(main), run_lesson(constraint['lesson'])]

    return run


@pytest.mark.live_examples(
    'The command line lessons are played on the example files they are written for.'
)
@pytest.mark.parametrize('case', [case for case in FITTING if 'cli' in interfaces_for(case)])
def test_visible_command_line_edits_and_fits_match_python_stages_and_final_pin(
    case, cli_successors
):
    # Keep the archived node identity while the public authoring system uses numbered lessons.
    for lesson, (passed, completed, declared), reasons in cli_successors(case):
        assert passed and completed == declared and declared > 0, (
            f'Every command of successor {lesson} runs and its independent result holds '
            f'for {case}: {completed}/{declared} commands passed. ' + '\n'.join(reasons)
        )
