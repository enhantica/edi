"""What the project loader says of a faulty folder, and which fault it says first.

Each case changes a few lines of the small LBCO simulation, and the case holds the changed lines.
The rule a value breaks is the one the message states; the wording is a pin of today's messages.
"""

import shutil
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
CLI = ROOT / 'docs/user/cli'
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
    'result-bank-name': (
        (
            '_fit_result.result_kind deterministic\nloop_\n_fit_result_bank.experiment_id\n'
            '_fit_result_bank.n_data_points\n_fit_result_bank.prof_wr_factor\nother 10 5.0'
        ),
        "_fit_result_bank row 'other' names no experiment of the project",
    ),
    'result-bank-points': (
        (
            '_fit_result.result_kind deterministic\nloop_\n_fit_result_bank.experiment_id\n'
            '_fit_result_bank.n_data_points\n_fit_result_bank.prof_wr_factor\nhrpt 1.5 5.0'
        ),
        "malformed _fit_result_bank.n_data_points '1.5'",
    ),
    'result-phase-name': (
        (
            '_fit_result.result_kind deterministic\nloop_\n_fit_result_phase.experiment_id\n'
            '_fit_result_phase.structure_id\n_fit_result_phase.bragg_r_factor\nhrpt other 2.0'
        ),
        "_fit_result_phase row ('hrpt', 'other') names no linked structure of the project",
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

# These two are plain value errors, not the loader's own type, and callers can tell them apart.
ANALYSIS_VALUE_ERRORS = {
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
    'single-quotes': (
        b"_edi.schema_version 3\n_metadata.title 'two words'\n",
        'project.edi _metadata.title has an unquoted value carrying whitespace',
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


@pytest.mark.parametrize('case', ANALYSIS_VALUE_ERRORS)
def test_scan_declaration_fault_is_a_plain_value_error(folder, case):
    lines, message = ANALYSIS_VALUE_ERRORS[case]
    write_analysis(folder, lines)
    error = refusal(folder)
    assert type(error) is ValueError, 'These two scan refusals keep their plain error type'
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
