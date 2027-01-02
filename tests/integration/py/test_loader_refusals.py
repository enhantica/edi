"""What the project loader says of a faulty folder, and which fault it says first.

Each case changes a few lines of the small LBCO simulation, and the case holds the changed lines.
The rule a value breaks is the one the message states; the wording is a pin of today's messages.
"""

import json
import shutil
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
CLI = ROOT / 'tests/fixtures/projects'
ANALYSIS = 'analysis/analysis.edi'
EXPERIMENT = 'experiments/hrpt.edi'
RECORD = 'project.edi'

ANALYSIS_REFUSALS = {
    'max-iterations': (
        '_minimizer.max_iterations 0',
        "malformed _minimizer.max_iterations '0' (need a positive integer)",
    ),
    'chi-square-tolerance': (
        '_minimizer.chi_square_tolerance 0',
        "malformed _minimizer.chi_square_tolerance '0' (need a positive number)",
    ),
    'shift-tolerance': (
        '_minimizer.shift_tolerance -1',
        "malformed _minimizer.shift_tolerance '-1' (need a positive number)",
    ),
    'two-stop-rule-items': (
        '_minimizer.stop_rules shift_su\n_minimizer.stop_rule shift_su',
        (
            '_minimizer.stop_rules and the older _minimizer.stop_rule are both declared; '
            'keep _minimizer.stop_rules'
        ),
    ),
    'older-stop-rule': (
        '_minimizer.stop_rule shift',
        "unknown _minimizer.stop_rule 'shift' (chi_square_change or shift_su)",
    ),
    'moments-near-zero': (
        '_minimizer.moments_near_zero maybe',
        "unknown _minimizer.moments_near_zero 'maybe' (try_exact_zero or keep_free)",
    ),
    'scan-flag': (
        '_sequential_fit.reverse yes',
        "malformed _sequential_fit.reverse 'yes' (need true or false)",
    ),
    'constraint-flag': (
        'loop_\n_constraint.id\n_constraint.expression\n_constraint.enabled\n1 "a = b" yes',
        "malformed _constraint.enabled 'yes' (need true or false)",
    ),
    'result-flag': (
        '_fit_result.result_kind deterministic\n_fit_result.success yes',
        "malformed _fit_result.success 'yes' (need true or false)",
    ),
    'scan-without-folder': (
        '_fitting_mode.type sequential',
        "_fitting_mode.type is 'sequential' but no _sequential_fit.data_dir is declared",
    ),
    'result-count': (
        '_fit_result.result_kind deterministic\n_fit_result.iterations 1.5',
        "malformed _fit_result.iterations '1.5' (need a whole number)",
    ),
    'result-bank-points': (
        (
            '_fit_result.result_kind deterministic\nloop_\n_fit_result_bank.experiment_id\n'
            '_fit_result_bank.n_data_points\n_fit_result_bank.prof_wr_factor\nhrpt 1.5 5.0'
        ),
        "malformed _fit_result_bank.n_data_points '1.5'",
    ),
    'result-phase-twice': (
        (
            '_fit_result.result_kind deterministic\nloop_\n_fit_result_phase.experiment_id\n'
            '_fit_result_phase.structure_id\n_fit_result_phase.bragg_r_factor\n'
            'hrpt lbco 2.0\nhrpt lbco 3.0'
        ),
        "_fit_result_phase has two rows for ('hrpt', 'lbco')",
    ),
    'correlation-above-one': (
        (
            'loop_\n_fit_parameter_correlation.id\n_fit_parameter_correlation.source_kind\n'
            '_fit_parameter_correlation.parameter_unique_name_i\n'
            '_fit_parameter_correlation.parameter_unique_name_j\n'
            '_fit_parameter_correlation.correlation\n'
            '1 deterministic lbco.cell.length_a hrpt.instrument.calib_twotheta_offset 1.5'
        ),
        "_fit_parameter_correlation row '1' has correlation '1.5' outside [-1, 1]",
    ),
}

FIT_RECORD_ROWS = {
    'result-bank-name': (
        (
            'loop_\n_fit_result_bank.experiment_id\n_fit_result_bank.n_data_points\n'
            '_fit_result_bank.prof_wr_factor\nhrpt 10 5.0\nother 20 6.0'
        ),
        'other',
        '_fit_result_bank.experiment_id',
    ),
    'result-phase-name': (
        (
            'loop_\n_fit_result_bank.experiment_id\n_fit_result_bank.n_data_points\n'
            '_fit_result_bank.prof_wr_factor\nhrpt 10 5.0\n'
            'loop_\n_fit_result_phase.experiment_id\n_fit_result_phase.structure_id\n'
            '_fit_result_phase.bragg_r_factor\nhrpt lbco 2.0\nhrpt other 3.0'
        ),
        'other',
        '_fit_result_phase.experiment_id',
    ),
    'fitted-parameter': (
        (
            'loop_\n_fit_result_parameter.id\n_fit_result_parameter.value\n'
            '_fit_result_parameter.uncertainty\n'
            'lbco.cell.length_a 3.88 0.1\nlbco.atom_site.gone.fract_x 0.25 0.01'
        ),
        'lbco.atom_site.gone.fract_x',
        '_fit_result_parameter.id',
    ),
    'start-parameter': (
        (
            'loop_\n_fit_parameter.id\n_fit_parameter.start_value\n'
            '_fit_parameter.start_uncertainty\n'
            'structure.cell.length_a 3.9 0.1\nstructure.gone.fract_x 0.25 0.01'
        ),
        'structure.gone.fract_x',
        '_fit_parameter.id',
    ),
    'start-uncertainty': (
        (
            'loop_\n_fit_parameter.id\n_fit_parameter.start_value\n'
            '_fit_parameter.start_uncertainty\n'
            'structure.cell.length_a 3.9 .\nstructure.gone.fract_x 0.25 .\n'
            'loop_\n_fit_start_state.id\n_fit_start_state.uncertainty\n'
            'structure.cell.length_a none\nstructure.gone.fract_x none'
        ),
        'structure.gone.fract_x',
        '_fit_start_state.id',
    ),
}


# These two are plain value errors, not the loader's own type, and callers can tell them apart.
SCAN_REFUSALS = {
    'parallel-fits': (
        '_sequential_fit.parallel_fits 0',
        "_sequential_fit.parallel_fits is '0' (need a whole number from 1 to 1024)",
    ),
    'two-file-patterns': (
        (
            '_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.dat\n'
            'loop_\n_sequential_fit_experiment.experiment_id\n'
            '_sequential_fit_experiment.file_pattern\nhrpt *.xye'
        ),
        '_sequential_fit.file_pattern and a _sequential_fit_experiment loop are both declared',
    ),
}

CONSTRAINT_REFUSALS = {
    'no-alias': (
        'loop_\n_constraint.expression\n"= b"',
        'crysta.domain.constraint_syntax',
        "'= b' names no alias left of an '='",
    ),
    'one-alias-twice': (
        'loop_\n_constraint.expression\n"a = b"\n"a = c"',
        'crysta.domain.constraint_target',
        "parameter 'a' is set by two constraints, 'a = b' and 'a = c'",
    ),
}

RECORD_REFUSALS = {
    'no-version': (
        b'_metadata.name sample\n',
        'project.edi declares no _edi.schema_version',
    ),
    'newer-version': (
        b'_edi.schema_version 4\n',
        "project.edi declares unsupported _edi.schema_version '4' (this loader reads 1..3)",
    ),
    'su-rule': (
        b'_edi.schema_version 3\n_su_format.rule iucr_20\n',
        "project.edi _su_format.rule is 'iucr_20', expected iucr_19 or iucr_99",
    ),
    'text-field-for-a-word': (
        b'_edi.schema_version 3\n_su_format.rule\n;\niucr_19\n;\n',
        'project.edi _su_format.rule has no value',
    ),
    'quote-inside-quotes': (
        b'_edi.schema_version 3\n_metadata.title "a"b"\n',
        'project.edi _metadata.title has a malformed quoted value',
    ),
    # The version line is 22 bytes with its line end and `_metadata.title "` is 17, so the bad
    # byte is at offset 39.
    'not-utf-8': (
        b'_edi.schema_version 3\n_metadata.title "\xff"\n',
        'is not valid UTF-8 (first invalid byte at offset 39)',
    ),
}


@pytest.fixture
def folder(tmp_path):
    copy = tmp_path / 'project'
    shutil.copytree(CLI / 'pd-neut-cwl_lbco_simulation/project', copy)
    return copy


def refusal(folder):
    with pytest.raises(ValueError) as caught:  # noqa: PT011 - each caller checks the type and text
        edi.Project.load(folder)
    return caught.value


def write_analysis(folder, lines):
    (folder / ANALYSIS).write_text(f'_edi.schema_version 3\n{lines}\n', encoding='utf-8')


@pytest.mark.parametrize('case', ANALYSIS_REFUSALS)
def test_analysis_fault_is_refused_by_name(folder, case):
    lines, message = ANALYSIS_REFUSALS[case]
    write_analysis(folder, lines)
    error = refusal(folder)
    assert type(error) is edi.IoError, 'A malformed analysis item raises the loader error type'
    assert message in str(error), 'The refusal names the item, its value and what it needs'
    assert str(folder / ANALYSIS) in str(error), 'The refusal names the analysis file'


@pytest.mark.parametrize('case', FIT_RECORD_ROWS)
def test_finished_fit_opens_without_a_row_for_a_removed_name(folder, tmp_path, capfd, case):
    rows, removed, header = FIT_RECORD_ROWS[case]
    result = (
        '_fit_result.result_kind deterministic\n'
        '_fit_result.success true\n'
        '_fit_result.scope single\n'
    )
    if case in {'start-parameter', 'start-uncertainty'}:
        fitted = FIT_RECORD_ROWS['fitted-parameter'][0]
        if case == 'start-uncertainty':
            broken = rows.replace('structure.gone.fract_x 0.25 .\n', '')
            write_analysis(folder, result + fitted + '\n' + broken)
            error = refusal(folder)
            assert type(error) is edi.IoError, 'A companion without its row is a loader error'
            assert f"_fit_start_state row '{removed}' names no _fit_parameter row" in str(error), (
                'A companion without its row is refused by its full name'
            )
        else:
            # The list of the fit names only what was fitted, here not the atom that is gone.
            unlisted = fitted.replace('lbco.atom_site.gone.fract_x 0.25 0.01', '')
            write_analysis(folder, result + unlisted + '\n' + rows)
            edi.Project.load(folder).save_as(tmp_path / 'unlisted')
            saved = (tmp_path / 'unlisted' / ANALYSIS).read_text(encoding='utf-8')
            assert 'structure.cell.length_a' in saved, 'The start value of the cell is still saved'
            assert removed not in saved, (
                'A start value of an atom that is gone is left out, also when no list names it'
            )
        rows = fitted + '\n' + rows
    write_analysis(folder, result + rows)
    capfd.readouterr()
    project = edi.Project.load(folder)
    notices = [
        line for line in capfd.readouterr().err.splitlines() if "The last fit's results" in line
    ]
    assert len(notices) == 1, 'Opening a fit record with a missing name gives one notice'
    assert 'the project no longer has' in notices[0] and 'outdated' in notices[0], (
        'The notice marks the result outdated because part of the fitted model is gone'
    )
    model = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
    changes = [
        row['text']
        for category in model['analysis_categories']
        if category['id'] == 'fit_result'
        for row in category['rows']
        if row['label'] == 'Changed since the fit'
    ]
    assert changes == ['a part the fit used was removed'], (
        'The report gives one removal mark even when the missing item owns several fit rows'
    )
    destination = tmp_path / 'saved'
    project.save_as(destination)
    saved = (destination / ANALYSIS).read_text(encoding='utf-8')
    assert header in saved, 'The surviving row of the same kind is still saved'
    assert removed not in saved, 'Saving omits the row whose model item is gone'
    if case == 'result-phase-name':
        assert any(line.split()[:3] == ['hrpt', 'lbco', '2'] for line in saved.splitlines()), (
            'Saving retains the Bragg R factor of the phase still linked to the fitted bank'
        )


@pytest.mark.parametrize('name', ['structure.cell.length_q', 'structure.gone.fract_q'])
def test_start_value_of_no_known_item_is_refused(folder, name):
    write_analysis(
        folder,
        '_fit_result.result_kind deterministic\n_fit_result.success true\n'
        'loop_\n_fit_result_parameter.id\n_fit_result_parameter.value\n'
        '_fit_result_parameter.uncertainty\nlbco.cell.length_a 3.88 0.1\n'
        + FIT_RECORD_ROWS['start-parameter'][0].replace('structure.gone.fract_x', name),
    )
    error = refusal(folder)
    assert type(error) is edi.IoError, 'A mistyped start row raises the loader error type'
    assert f"_fit_parameter row '{name}' names no parameter" in str(error), (
        'A name with no item of edi is a typing error, not a removed part, and is refused'
    )


@pytest.mark.parametrize('mistake', ['alias', 'constraint'])
def test_authored_relation_with_a_mistyped_name_is_refused(folder, mistake):
    alias_path = 'lbco.atom_site.gone.fract_x' if mistake == 'alias' else 'lbco.cell.length_a'
    expression = 'target = 3.9' if mistake == 'alias' else 'target = mistyped'
    write_analysis(
        folder,
        'loop_\n_alias.id\n_alias.parameter_unique_name\n'
        f'target {alias_path}\nloop_\n_constraint.id\n_constraint.expression\n'
        f'authored "{expression}"',
    )
    error = refusal(folder)
    assert type(error) is edi.DomainValidationError, 'An authored reference is a validation error'
    assert [item.code for item in error.diagnostics] == ['crysta.domain.constraint_reference'], (
        'Both authored reference errors keep the constraint reference diagnostic'
    )
    expected = (
        (alias_path, 'target', 'authored', 'Analysis') if mistake == 'alias' else ('mistyped',)
    )
    assert all(name in str(error) for name in expected), (
        'The refusal names the offending reference and identifies how to repair a dangling alias'
    )


@pytest.mark.parametrize('case', SCAN_REFUSALS)
def test_scan_declaration_fault_is_refused_by_name(folder, case):
    lines, message = SCAN_REFUSALS[case]
    write_analysis(folder, lines)
    error = refusal(folder)
    assert type(error) is edi.IoError, 'A wrong scan setting raises the loader error type'
    assert message in str(error), 'The refusal names the item and what it needs'
    assert str(folder / ANALYSIS) in str(error), 'The refusal names the analysis file'


@pytest.mark.parametrize('case', CONSTRAINT_REFUSALS)
def test_constraint_without_an_id_is_refused_with_its_code(folder, case):
    lines, code, message = CONSTRAINT_REFUSALS[case]
    write_analysis(folder, lines)
    error = refusal(folder)
    assert type(error) is edi.DomainValidationError, 'A constraint fault is a validation error'
    assert [item.code for item in error.diagnostics] == [code], 'The fault keeps its one code'
    assert message in str(error), 'The refusal quotes the constraint as written'
    assert str(folder / ANALYSIS) in str(error), 'The refusal names the analysis file'


@pytest.mark.parametrize('case', RECORD_REFUSALS)
def test_project_record_fault_is_refused_by_name(folder, case):
    content, message = RECORD_REFUSALS[case]
    (folder / RECORD).write_bytes(content)
    error = refusal(folder)
    assert type(error) is edi.IoError, 'A malformed project record raises the loader error type'
    assert message in str(error), 'The refusal names the item and what is wrong with it'
    assert str(folder / RECORD) in str(error), 'The refusal names the project record'


@pytest.mark.parametrize(
    ('value', 'message'),
    [
        (b"'two words", 'CIF line 2: unterminated quoted string'),
        (b'two words', "CIF line 2: unexpected token 'words'"),
    ],
    ids=['unclosed-single-quote', 'two-words-without-quotes'],
)
def test_project_record_value_that_does_not_end_is_refused(folder, value, message):
    (folder / RECORD).write_bytes(b'_edi.schema_version 3\n_metadata.title ' + value + b'\n')
    error = refusal(folder)
    assert type(error) is edi.SyntaxValidationError, 'The record is read as the other files are'
    assert message in str(error), 'The refusal names the line and what is wrong in it'
    assert str(folder / RECORD) in str(error), 'The refusal names the project record'


def test_project_record_value_in_single_quotes_is_read(folder):
    (folder / RECORD).write_bytes(b"_edi.schema_version 3\n_metadata.title 'two words'\n")
    assert edi.Project.load(str(folder)).metadata.title == 'two words', (
        'Single quotes hold a value of the project record as they do in the other files'
    )


def test_project_record_that_is_a_folder_is_refused(folder):
    (folder / RECORD).unlink()
    (folder / RECORD).mkdir()
    error = refusal(folder)
    assert type(error) is edi.IoError, 'A folder in place of the record is not a missing record'
    assert 'is present but is not a readable regular file (a directory)' in str(error), (
        'The refusal says what stands at the record name'
    )


@pytest.mark.skipif(sys.platform == 'win32', reason='Symlinks require Windows privileges')
@pytest.mark.parametrize(
    ('target', 'message'),
    [
        ('missing.edi', 'is not a readable regular file (a symlink that does not resolve)'),
        (RECORD, 'cannot be examined ('),
    ],
    ids=['dangling', 'loop'],
)
def test_project_record_link_that_leads_nowhere_is_refused(folder, target, message):
    (folder / RECORD).unlink()
    (folder / RECORD).symlink_to(target)
    error = refusal(folder)
    assert type(error) is edi.IoError, 'A link that leads nowhere is not a missing record'
    assert message in str(error), 'The refusal says why the record cannot be read'


def test_two_structure_files_with_one_name_are_refused(folder):
    shutil.copy(folder / 'structures/lbco.edi', folder / 'structures/second.edi')
    error = refusal(folder)
    assert type(error) is edi.IoError, 'Two structures of one name raise the loader error type'
    assert "two structure files declare the datablock 'lbco'" in str(error), (
        'The refusal names the datablock both files declare'
    )
    assert str(folder / 'structures/second.edi') in str(error), (
        'The refusal names the later file, as files are read by name'
    )


def test_analysis_fault_is_said_before_a_project_record_fault(folder):
    write_analysis(folder, '_minimizer.max_iterations 0')
    (folder / RECORD).write_bytes(b'_edi.schema_version 4\n')
    message = str(refusal(folder))
    assert '_minimizer.max_iterations' in message, 'The analysis file is read before the record'
    assert '_edi.schema_version' not in message, 'Only the first fault is said'


def test_missing_experiments_are_said_after_an_analysis_fault(folder):
    (folder / EXPERIMENT).unlink()
    assert 'project has no experiments/*.edi' in str(refusal(folder)), (
        'A folder without experiments is refused'
    )
    write_analysis(folder, '_minimizer.max_iterations 0')
    assert '_minimizer.max_iterations' in str(refusal(folder)), (
        'The analysis file is read before the experiments are counted'
    )


def test_linked_file_that_changed_is_left_out_with_a_warning(folder, capfd):
    text = (folder / EXPERIMENT).read_text(encoding='utf-8')
    kept = [line for line in text.splitlines() if not line.startswith('_data_range.')]
    # The digest is 64 zeros, which no file has.
    kept += ['_data_source.path data.xye', f'_data_source.digest {"0" * 64}', '']
    (folder / EXPERIMENT).write_text('\n'.join(kept), encoding='utf-8')
    (folder / 'data.xye').write_text('10 5 1\n20 6 1\n30 7 1\n', encoding='utf-8')
    capfd.readouterr()
    project = edi.Project.load(folder)
    said = capfd.readouterr().err
    assert "Warning: experiment 'hrpt': its data was not read: Data not found: " in said, (
        'The project opens and says which experiment has no data'
    )
    assert 'is not the file the project recorded' in said, 'The warning says why'
    assert len(project.experiments) == 1, 'The experiment stays in the project'


def test_time_of_flight_single_crystal_ignores_instrument_items(tmp_path, capfd):
    copy = tmp_path / 'project'
    shutil.copytree(CLI / 'sc-neut-tof_taurine-unknown_basic/project', copy)
    path = copy / 'experiments/senju.edi'
    text = path.read_text(encoding='utf-8')
    name = '_instrument.name SENJU\n'
    assert text.count(name) == 1, 'The example names its instrument once'
    path.write_text(
        text.replace(name, name + '_instrument.setup_twotheta_bank 90\n'), encoding='utf-8'
    )
    capfd.readouterr()
    edi.Project.load(copy)
    # The instrument's name and facility are kept, so only the added item is listed.
    assert (
        ': a time-of-flight single crystal has no instrument; '
        '_instrument.setup_twotheta_bank ignored' in capfd.readouterr().err
    ), 'The loader lists the instrument items it ignores'
