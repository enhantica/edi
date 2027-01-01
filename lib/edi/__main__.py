# SPDX-License-Identifier: BSD-3-Clause
"""``python -m edi`` — edi's command-line entry point.

    python -m edi fit <project-dir> [--dry] [--verbosity ...] [--report ...] [--stream]
    python -m edi calc <project-dir> [--dry] [--verbosity ...] [--report machine|human]
    python -m edi undo <project-dir> [--dry] [--verbosity ...] [--report machine|human]
    python -m edi magnetic {peaks,find-k,groups,add} ...
    python -m edi instrument {load,save} <project-dir> <experiment> [FILE] [--bank N]
    python -m edi report <project-dir> [--check] [--output PATH] [--offline|--online]
                         [--x-axis ...] [--correlation-threshold X]
                         [--exclude KEY ... | --include-all]
                         [--colour-scheme NAME] [--correlation-experiment NAME]

This exists because an example script was doing the job: ``examples/fit_ncaf.py`` had accreted
argument parsing, verbosity handling and two output formats, which made it an undeclared
public interface with no stability contract and a path that breaks the moment the file is
renamed. The example is an example again; this is the supported entry point.

**No formatting lives here.** Both reports are rendered by ``edi::core``
(``edi.machine_report`` and the streaming formatters), so this module, a notebook, and the later
desktop/WASM surfaces all render one implementation. This file only parses arguments, chooses a
stream, and prints.

Two channels with different jobs:

* ``--report machine`` is the *verification* channel — the versioned ``key=value`` record
  defined by crysta and emitted by the engine's own emitter, so ``crysta fit`` and
  ``edi fit`` can be compared with ``diff`` rather than by reading two terminals.
* ``--report human`` (the default) is the *user* channel, owned by edi and free to evolve.

Streams follow the contract: the selected report goes entirely to **stdout**, and **stderr carries
only what is not part of the contract** — warnings and errors. That is what keeps
``diff <(crysta fit P --verbosity compact) <(python -m edi fit P --report machine --verbosity
compact)`` a single comparison.
"""

from __future__ import annotations

import argparse
import contextlib
import contextvars
import ctypes
import errno
import hashlib
import io
import json
import math
import os
import shutil
import signal
import sys
import tempfile
import time
import warnings
from pathlib import Path
from typing import Self

import edi
from edi import _edi as _native
from edi import _project_output as _output
from edi._machine_records import schema_line

# One verbosity for both channels, so --verbosity means the same thing whichever --report is
# chosen.
_VERBOSITY = {
    'off': edi.VerbosityEnum.OFF,
    'compact': edi.VerbosityEnum.COMPACT,
    'full': edi.VerbosityEnum.FULL,
}


def _add_collection_commands(subcommands: argparse._SubParsersAction) -> None:
    """The data collection and the download commands that use it."""
    collection = subcommands.add_parser(
        'collection',
        help="list, find or fetch entries of EasyDiffraction's data collection (edi ADR-0068)",
    )
    collection.add_argument(
        '--source',
        type=_given,
        metavar='URL_OR_FOLDER',
        default=None,
        help='the collection: a base URL or a folder holding index.json (default: '
        "EDI_COLLECTION, else EasyDiffraction's collection on GitHub)",
    )
    actions = collection.add_subparsers(dest='action', required=True)
    listing = actions.add_parser('list', help='list the entries, one line each')
    listing.add_argument(
        '--kind', choices=('structure', 'experiment', 'data', 'project'), default=None
    )
    finding = actions.add_parser('find', help='print one entry as JSON')
    finding.add_argument('id')
    fetching = actions.add_parser('fetch', help="copy or download an entry's file into a folder")
    fetching.add_argument('id')
    fetching.add_argument(
        '--into',
        type=_given,
        metavar='DIR',
        default='.',
        help='the folder to write into (default: .)',
    )

    source_help = (
        "a collection's base URL or folder (default: EDI_COLLECTION, else EasyDiffraction's)"
    )
    tutorials_help = (
        "the tutorials' base URL or folder (default: EDI_TUTORIALS, else the docs site)"
    )
    list_data = subcommands.add_parser('list-data', help="list the collection's entries, numbered")
    list_data.add_argument(
        '--kind', choices=('structure', 'experiment', 'data', 'project'), default=''
    )
    download_data = subcommands.add_parser(
        'download-data', help='download an entry by id or listing number; a project is unpacked'
    )
    download_data.add_argument('name', help='the entry id, or its number in list-data')
    download_data.add_argument('-d', '--destination', type=_given, metavar='DIR', default='data')
    list_tutorials = subcommands.add_parser('list-tutorials', help='list the tutorials, numbered')
    download_tutorial = subcommands.add_parser(
        'download-tutorial', help='download a tutorial by id or listing number'
    )
    download_tutorial.add_argument('name', help='the tutorial id, or its number in list-tutorials')
    download_tutorial.add_argument(
        '-d', '--destination', type=_given, metavar='DIR', default='tutorials'
    )
    download_tutorial.add_argument('--ipynb', action='store_true', help='the notebook (default)')
    download_tutorial.add_argument('--py', action='store_true', help='the Python script')
    download_all = subcommands.add_parser('download-all-tutorials', help='download every tutorial')
    download_all.add_argument(
        '-d', '--destination', type=_given, metavar='DIR', default='tutorials'
    )
    for parser in (download_data, download_tutorial, download_all):
        parser.add_argument('-o', '--overwrite', action='store_true')
    for parser, help_text in (
        (list_data, source_help),
        (download_data, source_help),
        (list_tutorials, tutorials_help),
        (download_tutorial, tutorials_help),
        (download_all, tutorials_help),
    ):
        parser.add_argument(
            '--source', type=_given, metavar='URL_OR_FOLDER', default=None, help=help_text
        )


LOG_LEVELS = ('error', 'warning', 'info', 'debug')


def take_log_level(argv: list[str]) -> tuple[str, list[str]]:
    """The --log-level value (warning when absent) and the arguments without it."""
    level, kept, index = 'warning', [], 0
    while index < len(argv):
        argument = argv[index]
        if argument == '--log-level' and index + 1 < len(argv):
            level, index = argv[index + 1], index + 2
            continue
        if argument.startswith('--log-level='):
            level = argument.split('=', 1)[1]
        else:
            kept.append(argument)
        index += 1
    return level, kept


def _given(value: str) -> str:
    """A path or name on the command line; an empty one (an unset shell variable) is refused.

    Taken as not given, it would save a fit into the input project.
    """
    if not value:
        raise argparse.ArgumentTypeError('the value is empty')
    return value


def _positive_count(value: str) -> int:
    if not value.isascii() or not value.isdecimal():
        raise argparse.ArgumentTypeError('requires a positive integer')
    digits = value.lstrip('0')
    if not digits or len(digits) > 10 or int(digits) > 2**31 - 1:
        raise argparse.ArgumentTypeError('requires a positive integer within the supported range')
    return int(digits)


def _thread_count(value: str) -> int:
    return 0 if value == 'auto' else _positive_count(value)


def _magnetic_index(value: str) -> int:
    index = int(value)
    if not 0 <= index <= sys.maxsize:
        raise argparse.ArgumentTypeError('enter a non-negative row index')
    return index


def _add_overwrite(command: argparse.ArgumentParser) -> None:
    command.add_argument(
        '--overwrite',
        action='store_true',
        help='save over what another program changed in the project meanwhile, or put beside it '
        'in its .zip; without it the project is left as it is and the files are named, and a '
        'fit is kept in a new folder beside the project',
    )


def _add_performance_options(fit: argparse.ArgumentParser, calc: argparse.ArgumentParser) -> None:
    for parser in (fit, calc):
        parser.add_argument(
            '--threads',
            type=_thread_count,
            default=0,
            metavar='auto|N',
            help='threads per calculation (default: auto); never changes the results',
        )
    fit.add_argument(
        '--parallel-fits',
        type=_positive_count,
        default=1,
        metavar='N',
        help="scan files fitted together, when more than the project's parallel fits (default: "
        "those, else 1); in a sequential scan each group starts from the preceding group's "
        'result, so the count can change the results',
    )
    fit.add_argument(
        '--cores',
        type=_thread_count,
        default=None,
        metavar='auto|N',
        help="cores for fitting, spent as the fitting mode needs them, as the app's Cores for "
        'fitting does (auto: every core); given, it replaces --threads and --parallel-fits; '
        'never changes the results',
    )


def _add_bond_commands(subcommands: argparse._SubParsersAction) -> None:
    """`bonds`: a structure's bond rules per element pair and its bond length margin."""
    bonds = subcommands.add_parser(
        'bonds', help="list or set a structure's bond rules per element pair"
    )
    actions = bonds.add_subparsers(dest='action', required=True, metavar='ACTION')
    for name, text in (
        ('list', 'print each element pair with its range and whether it is set or automatic'),
        ('set', 'replace the automatic rule for one element pair and save the project'),
        ('reset', 'return one element pair to the automatic rule and save the project'),
        ('margin', 'set the bond length margin of the automatic rule and save the project'),
    ):
        action = actions.add_parser(name, help=text)
        action.add_argument('project', help='project directory')
        action.add_argument('structure', help="the structure's name")
        if name in {'set', 'reset'}:
            action.add_argument('element_1', help='one element of the pair')
            action.add_argument('element_2', help='the other element')
        if name == 'set':
            action.add_argument('min', type=float, help='the shortest bond, in angstrom')
            action.add_argument('max', type=float, help='the longest bond, in angstrom')
            action.add_argument('--off', action='store_true', help='never bond this pair')
        if name == 'margin':
            action.add_argument(
                'margin', type=float, help='added to the two covalent radii, in angstrom'
            )


def _add_magnetic_commands(subcommands: argparse._SubParsersAction) -> None:
    magnetic = subcommands.add_parser('magnetic', help='find k and analyse magnetic symmetry')
    actions = magnetic.add_subparsers(dest='action', required=True)
    peaks = actions.add_parser('peaks', help='show the suggested marks on a powder pattern')
    selection = peaks.add_mutually_exclusive_group()
    selection.add_argument('--all', action='store_true', help='show every mark candidate')
    selection.add_argument(
        '--unexplained', action='store_true', help='show residual peaks, strongest first'
    )
    find_k = actions.add_parser('find-k', help='rank propagation vectors for marked peaks')
    find_k.add_argument(
        '--peak',
        type=_magnetic_index,
        action='append',
        metavar='INDEX',
        help='select a zero-based index from peaks --all, repeat for each mark',
    )
    find_k.add_argument('--limit', type=_positive_count, help='show only the first N ranks')
    groups = actions.add_parser('groups', help='list the nodes and edges of the subgroup graph')
    groups.add_argument('--maximal', action='store_true', help='show only level 1 candidates')
    groups.add_argument('--moments', action='store_true', help='show allowed moment components')
    add = actions.add_parser('add', help='add one or more graph candidates to a project')
    add.add_argument(
        '--node', type=_magnetic_index, action='append', required=True, help='graph node index'
    )
    add.add_argument(
        '--parameters',
        choices=('moments', 'modes'),
        default='moments',
        help="describe each structure by its sites' moments (default) or by symmetry modes",
    )
    add.add_argument('--zero-moments', action='store_true', help='start every moment at zero')
    add.add_argument('--output', type=Path, help='save to this new project directory')
    for action in (peaks, find_k, groups, add):
        action.add_argument('project', help='project directory or .zip archive')
        action.add_argument('--parent', required=True, help='name of the crystal structure')
    for action in (peaks, find_k):
        action.add_argument('--experiment', required=True, help='name of the powder experiment')
    for action in (groups, add):
        action.add_argument(
            '--k',
            required=True,
            action='append',
            help='propagation vector, for example 0,0,0; repeat for several propagation vectors',
        )
        action.add_argument('--site', action='append', help='magnetic site ID, repeat to select')
        action.add_argument(
            '--include-zero', action='store_true', help='include groups that allow no moment'
        )


def _add_undo_command(subcommands: argparse._SubParsersAction) -> None:
    undo = subcommands.add_parser('undo', help='undo the last fit of a project directory')
    undo.add_argument('project', help='project directory previously fitted (and saved)')
    undo.add_argument(
        '--dry',
        action='store_true',
        help='preview: report what undo would restore without writing anything',
    )
    _add_overwrite(undo)
    undo.add_argument(
        '--verbosity',
        choices=('off', 'compact', 'full'),
        default='compact',
        help="how much to report: 'off' prints nothing, 'compact' the summary, 'full' adds "
        'every restored parameter (default: compact)',
    )
    undo.add_argument(
        '--report',
        choices=('machine', 'human'),
        default='machine',
        help="which channel to print: 'machine' (the default) is the versioned key=value record "
        "byte-comparable with `crysta undo`; 'human' is the readable view",
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog='python -m edi',
        description='Fit a complete .edi project directory.',
    )
    # Taken out of the arguments wherever it stands, as the standalone edi takes it (main).
    parser.add_argument(
        '--log-level',
        choices=LOG_LEVELS,
        help="messages to show: 'error', 'warning' (the default), 'info' or 'debug'",
    )
    subcommands = parser.add_subparsers(dest='command', required=True)
    # `fit` only. A speculative subcommand family would be inventing an interface nobody asked for;
    # this is what exists and what was requested.
    fit = subcommands.add_parser('fit', help='fit a project directory')
    fit.add_argument(
        'project',
        help='project directory (structures/, experiments/, analysis/) with embedded measured'
        ' data',
    )
    # The minimization conditions — descent, chi-square tolerance and iteration budget — are
    # declared in the project's analysis/analysis.edi (`_minimizer.*`), never on this command
    # line: like diffraction-lib's `fit`, it takes the project and --dry (plus the output-channel
    # options below). The valid descent ids are documented beside the other analysis.edi fields
    # (docs/user/guides/complete-project-loading.md).
    fit.add_argument(
        '--verbosity',
        choices=('off', 'compact', 'full'),
        default='compact',
        help="how much to report: 'off' prints nothing, 'compact' the summary, 'full' adds "
        'per-bank R-factors, every iteration and every fitted parameter (default: compact)',
    )
    fit.add_argument(
        '--report',
        choices=('machine', 'human'),
        default='human',
        help="which channel to print: 'human' is the readable view, 'machine' the versioned "
        'key=value record that is byte-comparable with `crysta fit` (default: human)',
    )
    fit.add_argument(
        '--stream',
        action='store_true',
        help='stream live per-iteration progress. The human report streams a single fit (rows '
        'appear as each iteration completes); this flag adds live record=progress records to the '
        'machine report, emitted before the terminal record=fit (default: off, so machine output '
        'is byte-identical to a non-streamed run). A SCAN (_fitting_mode.type sequential or '
        'independent) reports per-FILE progress on the human channel instead — one self-updating '
        'line on a TTY, one line per file otherwise, per-iteration rows at --verbosity full — '
        'and never streams on the machine channel: its per-file iteration sequences a single-fit '
        'progress record cannot honestly represent.',
    )
    # A fit PERSISTS the fitted project by default (the anchor's `fit [--dry]`); --dry opts
    # out and leaves the project tree byte-identical.
    fit.add_argument(
        '--dry',
        action='store_true',
        help='fit without writing: leave the project tree byte-identical (the default writes '
        'the fitted project back into its own directory)',
    )
    fit.add_argument(
        '--output',
        type=_given,
        metavar='DIR',
        help='save the project into DIR, a folder that must not exist yet, and write the results '
        'there; a .zip project is written back only this way',
    )
    _add_overwrite(fit)
    # The forward calculation, mirroring `crysta <project-dir> calc`. The output is the
    # versioned record=calc machine record, byte-comparable with crysta's by construction
    # (both render through crysta's own emitter).
    calc = subcommands.add_parser('calc', help='forward-calculate a project directory')
    _add_performance_options(fit, calc)
    calc.add_argument(
        'project',
        help='project directory (structures/, experiments/, analysis/) with embedded measured '
        'data or a declared _data_range grid',
    )
    calc.add_argument(
        '--dry',
        action='store_true',
        help='calculate without writing: leave the project tree byte-identical (the default '
        'writes the _data_calc series into each experiment file, replacing any previous '
        'calculated block)',
    )
    calc.add_argument(
        '--verbosity',
        choices=('off', 'compact', 'full'),
        default='compact',
        help="how much to report: 'off' prints nothing; 'compact' and 'full' are identical "
        'for a calculation — it has no iterations or parameters (default: compact)',
    )
    calc.add_argument(
        '--report',
        choices=('machine', 'human'),
        default='machine',
        help="which channel to print: 'machine' (the default) is the versioned record=calc "
        "byte-comparable with `crysta <dir> calc`; 'human' is the readable view",
    )
    calc.add_argument(
        '--output',
        type=_given,
        metavar='DIR',
        help='save the project into DIR, a folder that must not exist yet, and write the results '
        'there; a .zip project is written back only this way',
    )
    export = subcommands.add_parser(
        'export',
        help='write a copy for another program: export PROGRAM PROJECT DIRECTORY [--fixed]; '
        'or a project folder as one .zip archive: export PROJECT -o FILE (edi ADR-0052)',
    )
    export.add_argument(
        'arguments',
        nargs='+',
        metavar='ARGUMENT',
        help='PROGRAM PROJECT DIRECTORY, or PROJECT with -o; PROJECT is a project directory, '
        'its project.edi, or a .zip',
    )
    export.add_argument('-o', '--output', type=_given, metavar='FILE', help='the .zip to write')
    export.add_argument(
        '--fixed', action='store_true', help='with PROGRAM: nothing is free in the copy'
    )
    _add_undo_command(subcommands)
    instrument = subcommands.add_parser(
        'instrument', help="load or save an experiment's instrument (edi ADR-0129)"
    )
    actions = instrument.add_subparsers(dest='action', required=True, metavar='ACTION')
    for name, text in (
        ('load', "load an experiment's instrument and save the project"),
        ('save', "write the experiment's instrument as an IRF, INSTPRM or EDI file"),
    ):
        action = actions.add_parser(name, help=text)
        action.add_argument('project', help='project directory')
        action.add_argument('experiment', help="the experiment's name")
        if name in {'load', 'save'}:
            action.add_argument('file', help='the instrument file')
        if name == 'load':
            action.add_argument('--bank', help='the bank of a multi-bank file')
    for add_commands in (_add_collection_commands, _add_magnetic_commands, _add_bond_commands):
        add_commands(subcommands)
    report = subcommands.add_parser(
        'report',
        help="save a project's report into its reports folder, as the app's Save report does",
    )
    report.add_argument('project', help='project directory')
    report.add_argument(
        '--check',
        action='store_true',
        help='list each saved report as current, out of date or missing, writing nothing; '
        'exit 1 when one is not current',
    )
    report.add_argument(
        '--output',
        type=_given,
        metavar='PATH',
        default=None,
        help="write the HTML report to PATH instead of saving the ticked formats; the project's "
        'saved reports and their rows are left as they are',
    )
    libraries = report.add_mutually_exclusive_group()
    libraries.add_argument(
        '--offline',
        dest='offline',
        action='store_const',
        const=True,
        default=None,
        help='embed the chart libraries in the HTML report, for this run',
    )
    libraries.add_argument(
        '--online',
        dest='offline',
        action='store_const',
        const=False,
        help='load the chart libraries from the web, for this run',
    )
    report.add_argument(
        '--x-axis',
        choices=('native', 'd_spacing'),
        default=None,
        help="the charts' x axis for this run: the experiment's own (2θ or TOF) or d-spacing",
    )
    report.add_argument(
        '--correlation-threshold',
        type=float,
        default=None,
        metavar='X',
        help='the correlation chart shows the parameters whose strongest correlation '
        'reaches X (0 to 1), for this run',
    )
    groups = report.add_mutually_exclusive_group()
    groups.add_argument(
        '--exclude',
        action='append',
        default=None,
        metavar='KEY',
        help='leave a group out for this run (charts, correlations, reflections, data, '
        'evolution); repeat for several',
    )
    groups.add_argument(
        '--include-all', action='store_true', help='leave no group out, for this run'
    )
    report.add_argument(
        '--colour-scheme',
        choices=('main', 'colourBlindSafe'),
        default=None,
        metavar='NAME',
        help="the figure palette whose light colours the report's charts take (default: main)",
    )
    report.add_argument(
        '--correlation-experiment',
        default=None,
        metavar='NAME',
        help='in a fit of several experiments, the one whose parameters the correlation chart '
        'shows (default: the first)',
    )
    return parser


def run_fit(args: argparse.Namespace) -> int:
    # `--dry` promises a byte-identical tree. A scan writes analysis/results.csv DURING the
    # fit, before any persistence decision is reached, so its outputs go to a disposable
    # directory. Nothing is copied — the project is loaded and its scan data read IN PLACE,
    # and
    # `_dry_run_into` makes the disposable directory the project's path, where crysta's driver
    # writes the results (seeding them from the loaded project's committed rows, so a dry run
    # resumes exactly as a real one would). Every dry fit runs there, so whatever a fit writes
    # lands there, and the save below is skipped under --dry. The reports carry numbers and
    # status, never paths; the human header's project name is taken from the original argument.
    # The fit's result, its terminal record or summary and a cancelled scan's resume line are
    # written only once the output is where they say it is.
    terminal: list[str] = []
    warnings: list[str] = []
    try:
        code, project, unfitted = _fit_and_keep(args, terminal, warnings)
    except BaseException:
        try:
            _settle(args)
        except (ValueError, OSError) as refused:
            print(f'edi fit: {refused}', file=sys.stderr)
        raise
    kept = _settle(args)
    sys.stdout.write(''.join(terminal))
    sys.stdout.flush()
    # A value without a physical meaning is said beside the result; the exit code stays.
    for warning in warnings:
        print(f'edi fit: warning: {warning}', file=sys.stderr)
    if code == _EXIT_CANCELLED:
        print(_resume_hint(project, dry=args.dry, output=kept), file=sys.stderr)
    elif unfitted:
        print(f'edi fit: {unfitted}', file=sys.stderr)
        return 1
    return code


def _settle(args: argparse.Namespace) -> str | None:
    """Publish fit's private copy as the output once it was saved; returns where the run is kept.

    As before the copy was private, the output holds the project as saved before the fit, and
    whatever the fit saved since: the fitted project, or the finished files of a cancelled scan
    to resume from. A saved copy is never removed: when the output was taken meanwhile it stays
    where it is, and the refusal names it. A copy whose first save failed is removed, with the
    folders made for it.
    """
    staged = getattr(args, 'staged', None)
    args.staged = None
    if staged is not None and getattr(args, 'saved', False):
        try:
            _publish(staged, str(args.output), args.project)
        except (ValueError, OSError) as error:
            unsaved = getattr(args, 'unsaved', '')
            note = f'. {unsaved}' if unsaved else ''
            raise ValueError(f'{error}; this run is kept in {staged}{note}') from None
        return str(args.output)
    if staged is not None:
        shutil.rmtree(staged, ignore_errors=True)
        _remove_made(getattr(args, 'made', []))
    return None


def _fit_and_keep(
    args: argparse.Namespace, terminal: list[str], warnings: list[str]
) -> tuple[int, edi.Project, str]:
    with contextlib.ExitStack() as stack:
        project = _open(args)
        name = Path(args.output if args.staged is not None else args.project).name
        # Linked data is checked, from the cache or downloaded once, by the fit itself (ADR-0130).
        if args.dry:
            project._dry_run_into(
                stack.enter_context(tempfile.TemporaryDirectory(prefix='edi-dry-'))
            )
        verbosity = _VERBOSITY[args.verbosity]
        # The fit's results files are written once the project is saved: a refused save changes
        # no file.
        record = stack.enter_context(_native._HeldFitRecord())

        def keep(outcome: edi.FitResultBase) -> None:
            # The fitted project is saved as soon as the fit ends and before anything reports it:
            # the values the files round can change how the fit ended, and the save gives `outcome`
            # that ending. The human channel narrates the save; the machine channel's stdout is
            # the versioned record and nothing else. --dry and a cancelled fit save nothing.
            if _exit_code(outcome):
                return
            # Below the printed table instead where one is printed.
            if args.report != 'human' or verbosity == edi.VerbosityEnum.OFF or _is_scan(project):
                warnings.extend(warning.message for warning in outcome.warnings)
            if args.dry:
                record.write(outcome)
                return
            unsaved = project._save_fitted(outcome, args.overwrite)
            record.write(outcome, project)
            if args.staged is None and not project.location.is_dir():
                # A project opened from one file works in an unpacked folder: the file is written
                # again from that folder, with the results files in it.
                unsaved = project._save_silent(args.overwrite, True)
            if unsaved:
                args.unsaved = unsaved  # said with the kept copy when the output cannot be made
                warnings.append(unsaved)
            if args.report == 'human':
                # Said once it is true; a new output is in place only when the run is settled.
                where = args.output if args.staged is not None else project.location
                saved = f"Saving project to '{where}'\n"
                if args.staged is not None:
                    terminal.append(saved)
                else:
                    sys.stdout.write(saved)

        with _CancelOnSigint():
            held = _HELD.set(terminal)
            try:
                if args.report == 'human':
                    code = _run_human(project, verbosity, name, keep=keep)
                else:
                    code = _run_machine(project, verbosity, stream=args.stream, keep=keep)
            finally:
                _HELD.reset(held)
        # With --output everything was written into the private copy; _settle makes it the
        # output in one rename that never replaces anything.
        # The scan's notes are read here, while the folder a dry run wrote them to is still there.
        return code, project, project._scan_unfitted_reason()


# The conventional exit status of a run stopped by SIGINT (128 + 2).
_EXIT_CANCELLED = 130


class _CancelOnSigint:
    """The first Ctrl+C cancels cleanly; the second exits hard.

    The first SIGINT restores the default disposition and raises KeyboardInterrupt. The fit
    runs natively, so the handler runs at the engine's next cancel poll between iterations,
    where edi turns the KeyboardInterrupt into a clean cancel: the fit returns CANCELLED and a
    scan keeps every committed row as its resume point. With the default disposition back, a
    second SIGINT terminates the process at once. The previous handler is restored on exit.
    """

    def __init__(self) -> None:
        self._previous = None

    @staticmethod
    def _on_sigint(_signum: int, _frame: object) -> None:
        signal.signal(signal.SIGINT, signal.SIG_DFL)
        raise KeyboardInterrupt

    def __enter__(self) -> Self:
        self._previous = signal.signal(signal.SIGINT, self._on_sigint)
        return self

    def __exit__(self, *_exc: object) -> None:
        signal.signal(signal.SIGINT, self._previous)


def _exit_code(outcome: object) -> int:
    """130 for a cancelled fit (the SIGINT convention), else 0."""
    return _EXIT_CANCELLED if getattr(outcome, 'status', None) == edi.FitStatus.CANCELLED else 0


def _resume_hint(project: edi.Project, *, dry: bool, output: str | None = None) -> str:
    """The stderr line a cancelled run ends with: what was kept and how to continue."""
    if not _is_scan(project):
        return 'edi fit: cancelled - the project was left unchanged.'
    if dry:
        return 'edi fit: cancelled - a --dry run keeps nothing; the project was left unchanged.'
    if output is not None:
        return (
            f'edi fit: cancelled - every finished file is kept in {output}; run '
            f'"python -m edi fit {output}" to resume from the next file.'
        )
    return (
        'edi fit: cancelled - every finished file is kept; run the same command again to resume '
        'from the next file.'
    )


def _fit(project: edi.Project, *, keep=None, **kwargs: object):
    """Fit the project via the analysis facade (joint or single per its fitting mode).

    `keep`, given the outcome, saves the project before anything reports the fit.
    """
    outcome = project.analysis.fit(**kwargs)
    if keep is not None:
        keep(outcome)
    return outcome


def _is_scan(project: edi.Project) -> bool:
    """True iff the project declares a scan mode, whose progress a single-fit renderer cannot show.

    . A scan is N fits, so the single-fit streaming contract does not hold over it: the engine
    fires no whole-scan preamble (a fabricated one would report numbers no fit produced), and the
    per-iteration callbacks it does fire restart their numbering at every file. Rendering those
    through the single-fit streamer produced headerless rows, a first `change` computed against a
    synthetic zero, and several restarted sequences run together as if they were one descent.
    """
    # The ONE scan-mode set, from the package (edi/__init__.py), never a second copy here —
    # a duplicated enumeration in the CLI is the same drift class the mode contract just
    # paid for.
    # Independent without a declared scan fits each experiment alone and prints as a single fit
    # (edi ADR-0081).
    return project.analysis.fitting_mode in edi._SCAN_FITTING_MODES and project._scan_declared


def _cancel(cancel) -> dict:
    """The cancel subscriber as a keyword, or none: a call without one passes what it did."""
    return {} if cancel is None else {'should_cancel': cancel}


# Where fit's lines that report the ended run wait while `python -m edi fit` keeps its output;
# None (a notebook's fit) prints them as they come.
_HELD: contextvars.ContextVar[list[str] | None] = contextvars.ContextVar('_HELD', default=None)


def _run_human(
    project: edi.Project, verbosity, project_name: str, *, clock=time.monotonic, keep=None
) -> int:
    return _exit_code(human_fit(project, verbosity, project_name, clock=clock, keep=keep))


def _terminal_columns(*, tty: bool) -> int:
    if not tty:
        return 0
    try:
        return max(1, os.get_terminal_size(sys.stdout.fileno()).columns)
    except (OSError, ValueError, AttributeError):
        return 80


class _OpenRow:
    """The progress row a terminal shows in place, without a line end.

    Its last form, the count reached with every column filled and no time left, ends it once,
    whatever the throttle kept back, before anything else is printed: at the latest with the
    fit, also a refused or stopped one.
    """

    def __init__(self, last) -> None:
        self.last = last
        self.open = False

    def __enter__(self) -> None:
        pass

    def __exit__(self, *_: object) -> None:
        self.end()

    def end(self) -> None:
        if self.open:
            self.open = False
            sys.stdout.write(self.last() + '\n')
            sys.stdout.flush()

    def ended_before(self, keep):
        """`keep`, which may print, with the row ended first."""
        if keep is None:
            return None

        def keep_below_row(outcome: edi.FitResultBase) -> None:
            self.end()
            keep(outcome)

        return keep_below_row


def human_fit(
    project: edi.Project,
    verbosity,
    project_name: str,
    *,
    clock=time.monotonic,
    cancel=None,
    keep=None,
) -> edi.FitResultBase:
    """Fit `project`, printing the human report, and return the fit's outcome.

    `python -m edi fit` prints it, and `project.analysis.fit()` in a notebook. Under
    `python -m edi fit` the lines that report the ended fit wait in `_HELD`, printed once the
    fit's output is kept; the progress lines are printed as they come. `keep`, given the outcome,
    saves the project before those lines are made, so they tell what was saved.
    """
    put = sys.stdout.write if (held := _HELD.get()) is None else held.append
    # The human report streams for a SINGLE fit: the header + pre-fit row on `on_start`, each
    # iteration row as it completes, the summary after — killing the ~30 s silence. Nothing
    # here formats: the core owns every line (stream_header / iteration_line / summary_line /
    # parameter_table, and for a scan scan_progress_line / scan_summary); this only chooses
    # stdout, flushes per line, and threads `previous`.
    # `clock` is the injected time source for the scan progress line's elapsed/ETA —
    # a zero-argument callable returning seconds. Injected so the values are testable facts
    # rather than wall-clock reads inside assertions; production callers never pass it.
    if verbosity == edi.VerbosityEnum.OFF:
        if _is_scan(project):
            # The OFF contract prints nothing, but a scan fit still declares both scan-event
            # subscribers: the seam is part of the call contract, and OFF gates EMISSION, not
            # subscription. The no-op subscribers write nothing.
            outcome = _fit(
                project,
                keep=keep,
                **_cancel(cancel),
                on_scan_start=lambda _preamble: None,
                on_file_complete=lambda _record: None,
            )
        else:
            outcome = _fit(
                project, keep=keep, **_cancel(cancel)
            )  # run the fit, print nothing — the OFF contract
        return outcome

    if _is_scan(project):
        # The scan progress view — the whole-scan replacement for the single-fit streaming
        # this branch used to suppress outright. The core fires a scan
        # preamble (carrying the file total) and one completion event per fitted file; this
        # surface renders every line through the core's renderers (edi.scan_progress_line /
        # edi.scan_summary) and only chooses the emission mode: in place on a TTY, one line per
        # file when stdout is not one — notebook-tests, docs and CI read this output, and a
        # carriage return would pollute the logs those gates parse. Per-iteration output is
        # SUPPRESSED at default verbosity (a 213-file scan is ~165,000 iteration rows, which
        # moves the cursor and makes in-place updating impossible) and reachable at FULL, where
        # the progress lines fall back to one-per-file emission for the same cursor reason.
        stream_iterations = verbosity == edi.VerbosityEnum.FULL
        tty = bool(getattr(sys.stdout, 'isatty', lambda: False)()) and not stream_iterations
        started = clock()
        # Review-1 F2 — ONE population, ONE time basis. `tally` folds every committed row of THIS
        # SCAN exactly once: the preamble's already-committed resume rows first, then one per
        # file completed during this call. Every scan-wide quantity below (completed/ok/fail and
        # the χ² range) comes from that one fold, so no counter is seeded from history while the
        # facts beside it describe only this invocation. The fold is INCREMENTAL — the retired
        # form re-scanned every prior row on every event, so file N cost N and a 5 184-file scan
        # slowed quadratically. `prior` marks where this call's rows begin, and it exists for
        # exactly one reason: TIME. A committed row records iterations, never duration, so the
        # injected clock can only ever measure the rows after `prior`, and that count — not the
        # whole-scan total — is what the renderers receive as
        # `measured_completed`.
        # Prose note: this function must not contain the scan line's format literals — the core
        # owns every one of them — so the groups are described here by name, never quoted.
        # `measured` counts the rows this run fitted: a repeat replaces earlier rows, so the
        # tally's count alone does not tell them apart.
        state = {'total': None, 'elapsed': 0.0, 'measured': 0}
        tally = _ScanTally()
        prior = [0]
        previous = [0.0]
        variant = edi._edi._metric_variant(project)

        def _emit_progress(line: str) -> None:
            if tty:
                # The core returns the whole terminal update, or nothing when it throttles.
                sys.stdout.write(line)
            else:
                sys.stdout.write(line + '\n')
            sys.stdout.flush()

        def on_scan_start(preamble: object) -> None:
            state['total'] = preamble.total_files
            # Resume seeding: the rows an interrupted earlier run already committed join the
            # scan's population, so a resumed scan starts truthful (`39/213`, not `1/213`) AND
            # can still name the failures among them. Empty on a fresh scan; a preamble source
            # that carries no resume rows (a test fake) means the same thing.
            for row in getattr(preamble, 'completed_rows', []):
                tally.add(row)
            prior[0] = tally.completed
            sys.stdout.write(
                edi._edi._scan_progress_heading(
                    project_name,
                    project.fitting_mode == 'sequential',
                    state['total'],
                    prior[0] > 0,
                    _terminal_columns(tty=tty),
                )
                + '\n'
            )
            sys.stdout.flush()

        def _row(chi2: float, file_name: str, measured: int, *, final_row: bool = False) -> str:
            # Only the closing row names final_row; the others are the plain eleven-value call.
            extra = {'final_row': True} if final_row else {}
            return edi._edi._scan_progress_row(
                tally.completed,
                state['total'],
                state['elapsed'],
                measured,
                tally.ok,
                tally.failed,
                chi2,
                tally.chi2_min,
                tally.chi2_max,
                file_name,
                _terminal_columns(tty=tty),
                **extra,
            )

        def on_file_complete(record: object) -> None:
            tally.add(record)
            state['measured'] += 1
            state['elapsed'] = clock() - started
            row.open = tty
            _emit_progress(_row(record.reduced_chi_square, record.file_name, state['measured']))

        row = _OpenRow(
            lambda: _row(tally.last_chi2, tally.last_file, state['measured'], final_row=True)
        )

        def on_scan_iteration(record: object) -> None:
            sys.stdout.write(edi.iteration_line(record, previous[0], variant) + '\n')
            sys.stdout.flush()
            previous[0] = record.reduced_chi_square

        # The terminal FitResultBase serves only the exit status here: the scan summary below is
        # the whole scan's report, while summary_line / parameter_table describe ONE fit's
        # terminal state, which a scan does not have.
        with row:
            outcome = _fit(
                project,
                keep=row.ended_before(keep),
                **_cancel(cancel),
                on_scan_start=on_scan_start,
                on_file_complete=on_file_complete,
                **({'on_iteration': on_scan_iteration} if stream_iterations else {}),
            )
        # The last row is the scan's summary (the core owns its format): a run that fitted no new
        # file prints it once from what the earlier runs left. Its time is the one read at the
        # last completed file, so the count and the time describe the same moment.
        if state['measured'] == 0:
            put(row.last() + '\n')
        put(edi._edi._scan_outcome_line(outcome))
        for line in (_skipped_line(project), *_pattern_lines(outcome)):
            put(line + '\n' if line else '')
        sys.stdout.flush()
        return outcome

    return _single_fit(project, verbosity, project_name, cancel, put, keep)


def _pattern_lines(outcome: edi.FitResultBase) -> list[str]:
    """Where a scan's fit saved its patterns, and why it could not save them all."""
    lines = []
    if outcome.patterns_saved:
        lines.append(f'Patterns saved in analysis/patterns: {outcome.patterns_saved}')
    if outcome.patterns_problem:
        lines.append(f'The patterns were not all saved: {outcome.patterns_problem}')
    return lines


def _skipped_line(project: edi.Project) -> str:
    """What the scan's results index says about its skipped and refused files.

    The index reads analysis/scan-notes.csv by the rule the app and crysta's resume apply, so a
    file that breaks it is reported as a diagnostic, never as some other state.
    """
    notes = getattr(project, '_scan_notes', None)
    if notes is None or getattr(getattr(project, 'metadata', None), 'path', None) is None:
        return ''
    try:
        report = notes()
    except ValueError as error:
        return f'Scan notes: {error}'
    files, points, refused = report['skipped'], report['negative_points'], report['refused']
    out = []
    if files or points:
        out.append(
            f'Skipped: {files} file(s) with no intensity above zero or whose fit could not start, '
            f'{points} point(s) with a zero or negative intensity'
        )
    empty = report.get('empty', [])
    out.extend(f'  {name}: no intensity above zero' for name in empty[:10])
    if len(empty) > 10:
        out.append(f'  ... and {len(empty) - 10} more')
    if refused:
        out.append(f'Refused: {len(refused)} file(s), skipped or recorded as failed')
        out.extend(f'  {name}: {why}' for name, why in refused[:10])
        if len(refused) > 10:
            out.append(f'  ... and {len(refused) - 10} more')
    if out:
        out.append('(analysis/scan-notes.csv)')
    return '\n'.join(out)


class _ScanTally:
    """The scan-wide aggregates, folded one committed row at a time, one row per file.

    A file's new row replaces its earlier one: a repeat fit's preamble carries the previous
    rows and its callbacks the replacements, and each file counts once. Constant work per new
    row, so a scan's progress costs the same at file 5 000 as at file 1.
    """

    def __init__(self) -> None:
        self.rows: dict[str, tuple[float, bool]] = {}
        self.ok = 0
        self.chi2_min = float('nan')
        self.chi2_max = float('nan')
        # The last completed row's, a resumed run's included, so a final row is complete.
        self.last_chi2 = float('nan')
        self.last_file = ''

    @property
    def completed(self) -> int:
        return len(self.rows)

    @property
    def failed(self) -> int:
        return self.completed - self.ok

    def add(self, record: object) -> None:
        chi = record.reduced_chi_square
        name = getattr(record, 'file_name', '')
        earlier = self.rows.pop(name, None)
        if earlier is not None:
            self.ok -= 1 if earlier[1] else 0
        self.rows[name] = (chi, bool(record.converged))
        self.ok += 1 if record.converged else 0
        if earlier is not None and earlier[0] in {self.chi2_min, self.chi2_max}:
            values = [value for value, _ in self.rows.values() if not math.isnan(value)]
            self.chi2_min = min(values, default=float('nan'))
            self.chi2_max = max(values, default=float('nan'))
        elif not math.isnan(chi):  # a refused file has none
            self.chi2_min = chi if math.isnan(self.chi2_min) else min(self.chi2_min, chi)
            self.chi2_max = chi if math.isnan(self.chi2_max) else max(self.chi2_max, chi)
        self.last_chi2, self.last_file = chi, name


def _stream_single_fit(project: edi.Project, verbosity, project_name: str) -> int:
    return _exit_code(_single_fit(project, verbosity, project_name))


def _single_fit(
    project: edi.Project, verbosity, project_name: str, cancel=None, put=None, keep=None
):
    put = sys.stdout.write if put is None else put
    # The `change` basis is the previous row's reduced chi2; iteration 1's basis is the pre-fit
    # row's, so it shows its improvement over the initial model. Boxed for the callbacks.
    previous = [0.0]
    # The metrics are named by the fit's sample form: a single crystal's are R(F²) and wR(F²).
    variant = edi._edi._metric_variant(project)

    def on_start(preamble: object) -> None:
        sys.stdout.write(edi.stream_header(preamble, project_name, variant))
        sys.stdout.flush()
        previous[0] = preamble.pre_fit.reduced_chi_square

    def on_iteration(record: object) -> None:
        sys.stdout.write(edi.iteration_line(record, previous[0], variant) + '\n')
        sys.stdout.flush()
        previous[0] = record.reduced_chi_square

    outcome = _fit(
        project, on_iteration=on_iteration, on_start=on_start, keep=keep, **_cancel(cancel)
    )
    put(edi.summary_line(outcome, variant))
    put(edi.sample_broadening_summary(project))
    if verbosity == edi.VerbosityEnum.FULL:
        put(edi.parameter_table(outcome, project))
    if not _exit_code(outcome):
        put(edi._edi._fit_notes_text(project))
    if outcome._results_problem:
        put(f'{outcome._results_problem}\n')
    sys.stdout.flush()
    return outcome


def _run_machine(project: edi.Project, verbosity, *, stream: bool, keep=None) -> int:
    # The machine channel is the versioned contract on stdout. With --stream, a record=progress is
    # written (flushed) after each accepted step, BEFORE the terminal record=fit; without it, the
    # output is byte-identical to a non-streamed run so the conformance is unaffected. At
    # verbosity off the record is empty, so streaming nothing is the honest OFF behaviour.
    if stream and verbosity != edi.VerbosityEnum.OFF and not _is_scan(project):

        def on_iteration(record: object) -> None:
            sys.stdout.write(edi.progress_report(record))
            sys.stdout.flush()

        outcome = _fit(project, keep=keep, on_iteration=on_iteration)
    else:
        outcome = _fit(project, keep=keep)
    # `end=''` because the core's reports are already newline-terminated, and an extra blank line
    # would be a spurious diff against `crysta fit`.
    # Given `terminal`, the record waits there for the caller, who writes it once the fit's output
    # is kept: a run has one terminal record, and a refused output's is the error record.
    report = edi.machine_report(project, outcome, verbosity)
    terminal = _HELD.get()
    if report and terminal is not None:
        terminal.append(report)
    elif report:
        print(report, end='')
    return _exit_code(outcome)


def _load(command: str, path: str) -> edi.Project:
    """The project at `path`. A constraint it waits for is said at once, on a line of its own."""
    with warnings.catch_warnings(record=True) as told:
        warnings.simplefilter('always')
        project = edi.Project.load(path)
    for warning in told:
        text = str(warning.message)
        if text.startswith('crysta.domain.constraint_displacement'):
            print(f'edi {command}: {text}', file=sys.stderr)
        else:
            warnings.warn_explicit(
                warning.message, warning.category, warning.filename, warning.lineno
            )
    return project


def _open(args: argparse.Namespace, *, save_output: bool = True) -> edi.Project:
    """Load the command's project; with --output, work in a private copy beside it.

    A .zip project (edi ADR-0052) is never a command's output: without --output nothing is written
    back, as under --dry, and its archive is left as it was (Project.save() in Python rewrites it).
    With --output, fit saves the project into a private folder beside the output and works there;
    run_fit publishes that folder as the output once, at the end. Calc passes
    ``save_output=False``: it makes its own copy.
    """
    args.staged = None
    args.saved = False
    args.made = []
    if getattr(args, 'output', None) and not args.dry:
        # Before anything is read, and alike whether or not calc has a pattern to keep: a single
        # crystal writes nothing, but an --output it could not use is still refused.
        _check_output(str(args.output), args.project)
    project = _load(getattr(args, 'command', 'fit'), args.project)
    if getattr(args, 'output', None) and not args.dry:
        if save_output:
            args.staged = _private_folder(str(args.output), args.made)
            project._save_as_silent(str(args.staged))
            # While the fit runs too, the copy is no more open than the project (ADR-0137).
            _native._set_new_folder_access(args.staged, _project_folder(args.project))
            args.saved = True
    elif Path(args.project).suffix.lower() == '.zip' and not args.dry:
        print(
            f'edi {args.command}: {args.project} is an archive; nothing is written back '
            '(give --output DIR to keep the results)',
            file=sys.stderr,
        )
        args.dry = True
    return project


def run_export(args: argparse.Namespace) -> int:
    """Write a copy for another program, or the project's folder as one .zip archive.

    The copy is the native `edi export`'s; the archive is the one every surface writes.
    """
    if args.output is None:
        if len(args.arguments) != 3:
            raise ValueError('export needs PROGRAM PROJECT DIRECTORY, or PROJECT -o FILE')
        program, project, directory = args.arguments
        print(_load('export', project).export(program, directory, fixed=args.fixed))
        return 0
    if len(args.arguments) != 1 or args.fixed:
        raise ValueError('export -o FILE takes one PROJECT and no --fixed')
    project = args.arguments[0]
    found = Path(args.output).absolute().resolve()
    for given in {Path(project).absolute(), Path(_project_folder(project)).absolute()}:
        item = given.resolve()
        if found == item or item in found.parents:
            raise ValueError(f'--output {args.output} is the input project or lies inside it')
    _load('export', project).export_zip(args.output)
    return 0


def run_instrument(args: argparse.Namespace) -> int:
    """The instrument file of one experiment, as the native `edi instrument` command."""
    if args.action != 'save' and Path(args.project).suffix.lower() == '.zip':
        raise ValueError(f'instrument {args.action} needs a project folder, not an archive')
    project = _load(args.command, args.project)
    if args.experiment not in project.experiments:
        raise ValueError(f"the project has no experiment '{args.experiment}'")
    experiment = project.experiments[args.experiment]
    if args.action == 'save':
        experiment.save_instrument_file(args.file)
        return 0
    experiment.load_instrument_file(args.file, args.bank)
    project.save()
    if experiment.instrument_file_note:
        print(experiment.instrument_file_note, file=sys.stderr)
    return 0


def run_bonds(args: argparse.Namespace) -> int:
    """A structure's bond rules per element pair and its margin, as the native `edi bonds`."""
    if args.action != 'list' and Path(args.project).suffix.lower() == '.zip':
        raise ValueError(f'bonds {args.action} needs a project folder, not an archive')
    project = _load(args.command, args.project)
    if args.structure not in project.structures:
        raise ValueError(f"the project has no structure '{args.structure}'")
    structure = project.structures[args.structure]
    if args.action == 'list':
        print('pair\tmin\tmax\tbonded\trule')
        for first, second, low, high, enabled, declared in _native._bond_pair_rows(structure):
            bonded = 'yes' if enabled else 'no'
            rule = 'set' if declared else 'automatic'
            print(f'{first}-{second}\t{low:g}\t{high:g}\t{bonded}\t{rule}')
        return 0
    if args.action == 'margin':
        structure.geom.bond_distance_inc = args.margin
    else:
        rules = dict(structure.geom.bond_rules)
        pair = (args.element_1, args.element_2)
        for held in (pair, pair[::-1]):
            rules.pop(held, None)
        if args.action == 'set':
            rules[pair] = (args.min, args.max, not args.off)
        structure.geom.bond_rules = rules
    project.save()
    return 0


def run_magnetic(args: argparse.Namespace) -> int:
    """Run the same peak detection, ranking and magnetic group analysis as the app."""
    project = _load(args.command, args.project)
    if args.action in {'peaks', 'find-k'}:
        _native._prepare_magnetic_bank(
            project, args.experiment, args.parent, args.action == 'peaks' and args.unexplained
        )
        if args.action == 'peaks':
            return _print_magnetic_peaks(project, args)
        rows = edi.magnetic_k_search(project, args.experiment, args.parent, args.peak)
        print('Rank\tk\tLabel\tIndexed\tParent cells\tWorst misfit\tVerdict\tPeak roles')
        for rank, row in enumerate(rows[: args.limit], 1):
            roles = ', '.join(role or 'unindexed' for role in row['roles'])
            print(
                f'{rank}\t{row["k"]}\t{row["label"]}\t{row["explained"]}\t'
                f'{row["parent_cells"]}\t{row["worst_misfit"]:.2f}\t{row["verdict"]}\t{roles}'
            )
        return 0

    k = args.k[0] if len(args.k) == 1 else args.k
    graph = edi.magnetic_candidate_graph(project, args.parent, k, args.site, args.include_zero)
    if args.action == 'groups':
        return _print_magnetic_groups(graph, args)
    if args.output is None and Path(args.project).suffix.lower() == '.zip':
        raise ValueError('give --output DIR to add candidates to a copy of an archive')
    if args.output is not None:
        target = _output_path(args.output)
        if target.exists() or target.is_symlink():
            raise ValueError(f'output path already exists: {args.output}')
    result = edi.add_magnetic_candidates(
        project, args.parent, graph, args.node, not args.zero_moments, args.parameters
    )
    if args.output is None:
        project.save()
    else:
        _save_as_new(project, args.output, args.project)
    for name in result['added']:
        print(f'Added {name}')
    for name in result['without_intensity']:
        print(f'{name}: no magnetic intensity at the measured reflections', file=sys.stderr)
    return 0


def _print_magnetic_peaks(project: edi.Project, args: argparse.Namespace) -> int:
    if args.unexplained:
        rows = edi.magnetic_unexplained_peaks(project, args.experiment, args.parent)
    else:
        rows = edi.magnetic_mark_candidates(project, args.experiment, args.parent)
        if not args.all:
            rows = [row for row in rows if row['suggested']]
    data = project.experiments[args.experiment].data
    axis = '2θ (deg)' if isinstance(data, edi.PdCwlData) else 'TOF (μs)'
    print(f'Index\t{axis}\td (Å)\tSignificance\tSuggested')
    for row in rows:
        mark = 'yes' if row['suggested'] else 'no'
        print(f'{row["index"]}\t{row["x"]:.4f}\t{row["d"]:.4f}\t{row["significance"]:.2f}\t{mark}')
    return 0


def _print_magnetic_groups(graph: edi.MagneticCandidateGraph, args: argparse.Namespace) -> int:
    print(f'Magnetic cell {graph.cell} ({graph.parent_cells} parent cells)')
    print(f'Magnetic sites {", ".join(graph.sites)}')
    if graph.parent['bns']:
        print(f'Grey parent {graph.parent["bns"]} {graph.parent["name"]}')
    header = 'Node\tBNS\tName\tType\tLevel\tEmbedding\tNet moment\tSubgroups'
    print(f'{header}\tAllowed components' if args.moments else header)
    for index, row in enumerate(graph.nodes):
        if args.maximal and row['level'] != 1:
            continue
        edges = ','.join(str(node) for node in row['subgroups'])
        net = 'yes' if row['net_moment'] else 'no'
        line = (
            f'{index}\t{row["bns"]}\t{row["name"]}\t{row["type"]}\t{row["level"]}\t'
            f'{row["embedding"]}\t{net}\t{edges}'
        )
        if args.moments:
            moments = (
                edi.magnetic_candidate_moments(graph, index)
                if row['moment_allowed'] and row['bns']
                else ''
            )
            line += f'\t{moments}'
        print(line)
    return 0


def _has_pattern(experiment) -> bool:
    """Whether calc writes a series for the experiment: all but a single crystal.

    Asked of its type, not its data: linked measured data arrive with the calculation (ADR-0130).
    """
    return experiment.experiment_type.sample_form != edi.SampleFormEnum.SINGLE_CRYSTAL


def _calc_target(directory: str, project, experiment) -> Path:
    """The experiment document a calc writes back into; the banks of an experiment share one.

    ADR-0016: the path comes from the one name -> path decision (``edi._experiment_file``),
    which refuses by name a datablock name outside the persisted-name domain -- this module
    composes no path from a name itself.
    """
    path = Path(directory) / edi._experiment_file(project, experiment.name)
    if not path.is_file():
        # An experiment read from a CIF keeps that file until the project is saved.
        cif = edi._cif_experiment_file(str(path.parent), experiment.name)
        if cif is None:
            raise ValueError(f'cannot write calculated series: {path} does not exist')
        return Path(cif)
    return path


def _project_folder(project: str) -> str:
    """The folder calc writes into: a project.edi names its folder, as Project.load reads it.

    A project.edi names its folder even while it is missing, as the loader takes it: a stopped
    folder save leaves it so until the folder is recovered.
    """
    path = Path(project)
    if path.name == 'project.edi' and not path.is_dir():
        return str(path.parent)
    return str(path.parent) if path.is_file() and path.suffix.lower() == '.edi' else project


def _output_path(output: str | Path) -> Path:
    """The folder --output names, with `..` taken from the text as the native command does.

    So `sub/../result` is `result`, and no folder `sub` is made on the way to it.
    """
    return Path(os.path.normpath(Path(output).absolute()))


def _check_output(output: str, source: str) -> None:
    """Refuse an --output that exists or overlaps the input: only a new folder is written."""
    target = _output_path(output)
    found = target.resolve()
    for given in {Path(source).absolute(), Path(_project_folder(source)).absolute()}:
        item = given.resolve()
        if found == item or item in found.parents or found in item.parents:
            raise ValueError(
                f'--output {output} is the input project or overlaps it: give a new folder'
            )
    if target.exists() or target.is_symlink():
        raise ValueError(_EXISTS.format(output=output))
    _check_stopped_save(target, output)  # looked at again when the result is put there


_EXISTS = '--output {output} already exists: give a new folder'

_RENAME_NOREPLACE = 1  # Linux renameat2
_RENAME_EXCL = 4  # macOS renamex_np
_AT_FDCWD = -100


def _publish(source: Path, output: str, project: str) -> None:
    """Move the finished folder to --output, refusing if anything is there by now.

    It takes the permissions of the folder of ``project``, the command's input (ADR-0137).

    The rename itself refuses, so nothing at the path is ever replaced, emptied or removed, and
    on a refusal the path is never touched again.
    """
    target = _output_path(output)
    _native._set_new_folder_access(source, _project_folder(project))
    # Held from the last look to the rename, so no save of a project there can start in between.
    with _native._ProjectLock(str(target), settle=False):
        _check_stopped_save(target, output)
        _rename_no_replace(source, target, output)


def _check_stopped_save(target: Path, output: str) -> None:
    """A stopped save leaves its path empty, the earlier project beside it: not a free name."""
    if _native._stopped_save_beside(str(target)):
        raise ValueError(
            f'--output {output}: a save was stopped there; open that project to get it back, '
            'or give a new folder'
        )


def _rename_no_replace(source: Path, target: Path, output: str) -> None:
    if os.name == 'nt':
        try:
            source.rename(target)  # Windows never renames over an existing entry
        except FileExistsError:
            raise ValueError(_EXISTS.format(output=output)) from None
        return
    libc = ctypes.CDLL(None, use_errno=True)
    paths = (os.fsencode(source), os.fsencode(target))
    if sys.platform == 'darwin':
        result = libc.renamex_np(*paths, ctypes.c_uint(_RENAME_EXCL))
    else:
        result = libc.renameat2(
            _AT_FDCWD, paths[0], _AT_FDCWD, paths[1], ctypes.c_uint(_RENAME_NOREPLACE)
        )
    if result == 0:
        return
    code = ctypes.get_errno()
    if code in {errno.EEXIST, errno.ENOTEMPTY}:
        raise ValueError(_EXISTS.format(output=output))
    if code in {errno.EINVAL, errno.ENOSYS, errno.ENOTSUP}:
        raise ValueError(
            f'--output {output}: this drive cannot add a folder without the risk of replacing '
            'one; give a .zip or .h5 file there, or a folder on this computer'
        )
    raise OSError(code, os.strerror(code), str(target))


def _save_as_new(project: edi.Project, output: Path, source: str) -> None:
    """Save As a folder that must not exist: saved privately beside it, then moved there.

    The rename never replaces what appeared at the path meanwhile. A .zip or .h5 is one file,
    written to a name nothing holds by the same rule. ``source`` is the command's input.
    """
    if output.suffix.lower() in {'.zip', '.h5'}:
        print(f"Saving project to '{output}'")
        target = _output_path(output)
        try:
            project._save_as_new_archive(target)
        except edi.IoError as error:
            # A copy that stopped part way is there too, and its own error says so.
            unfinished = 'could not be saved completely' in str(error)
            if not unfinished and (target.exists() or target.is_symlink()):
                raise ValueError(_EXISTS.format(output=output)) from None
            raise
        return
    print(f"Saving project to '{output}'")
    made: list[Path] = []
    staged = _private_folder(str(output), made)
    try:
        project._save_as_silent(str(staged))
        _publish(staged, str(output), source)
    except BaseException:
        shutil.rmtree(staged, ignore_errors=True)
        _remove_made(made)
        raise


def _make_parents(output: str) -> list[Path]:
    """Create the folders --output needs, so the copy is staged where it lives.

    Returns the folders this run made, innermost first. A folder another run makes meanwhile is
    used as it is and is not this run's to remove.
    """
    made: list[Path] = []
    for _ in range(100):
        missing = []
        parent = _output_path(output).parent
        while not parent.exists():
            missing.append(parent)
            parent = parent.parent
        try:
            for folder in reversed(missing):
                try:
                    folder.mkdir()
                except FileExistsError:
                    continue
                made.insert(0, folder)
        except FileNotFoundError:
            continue  # a folder on the way was removed meanwhile: walk again from what is there
        return made
    raise OSError(f'cannot make the folders for {output}')


def _remove_made(made: list[Path]) -> None:
    """Remove the folders this run made, innermost first, each only while it is empty.

    One rmdir per folder, which refuses a folder another run has put something in, so nothing of
    theirs goes and a refusal here never replaces the run's own error.
    """
    for folder in made:
        with contextlib.suppress(OSError):
            folder.rmdir()


def _private_folder(output: str, made: list[Path]) -> Path:
    """An empty folder for the run's copy in the same folder as its --output.

    The writer makes linked data paths relative to the folder it saves into; a sibling of the
    final folder gives the same relative paths, and publishing it is a rename. The folders on
    the way are made when missing, also when another run removes one it made meanwhile; the ones
    made here are added to `made`.
    """
    target = _output_path(output)
    for _ in range(100):
        made.extend(_make_parents(output))
        try:
            return Path(tempfile.mkdtemp(prefix=f'.{target.name}.', dir=target.parent))
        except FileNotFoundError:
            continue
    raise OSError(f'cannot make a private folder beside {output}')


def _documents_read(project: str, targets: list, state: tuple, texts: dict) -> dict[Path, str]:
    """Each target document as read before the load, by path: its series go into these bytes.

    Another file that changed during the load refuses; a document is checked again when it is
    written (ADR-0137), where a change only to the series this calc rewrites is no change.
    """
    read = {
        path: texts.get(os.path.realpath(path)) or path.read_bytes().decode('utf-8')
        for path in targets
        if path is not None
    }
    written = {os.path.realpath(path) for path in read}
    if read and _without(_source_state(project), written) != _without(state, written):
        raise ValueError(f'{project} changed while calc read it: run calc again')
    return read


def _inputs_check(project: str, state: tuple, read: dict):
    """The check calc's in-place write runs under the project's lock before anything moves.

    The inputs must still be the ones calculated from (ADR-0137): every file of the project but the
    documents written, which the write checks by their bytes.
    """
    written = {os.path.realpath(path) for path in read}

    def unchanged() -> None:
        if _without(_source_state(project), written) != _without(state, written):
            raise ValueError(f'{project} changed while calc ran: run calc again')

    return unchanged


def _document_texts(state: tuple) -> dict[str, str]:
    """Each .edi document of a source state's files, by resolved path, as it reads now."""
    texts = {}
    for _, real, *_ in state:
        if real.lower().endswith(('.edi', '.cif')):
            try:
                texts[real] = Path(real).read_bytes().decode('utf-8')
            except (OSError, UnicodeDecodeError):
                continue
    return texts


def _without(state: tuple, documents: set) -> tuple:
    """A source state without the given documents, by resolved path."""
    return tuple(entry for entry in state if entry[1] not in documents)


def _source_state(source: str) -> tuple:
    """Every file of the source with its size and change time.

    Equal before and after two reads, so both reads saw one state of the source.
    """
    root = Path(_project_folder(source))
    if root.is_file():
        files = [root]
    else:
        # Linked folders are followed, as the project reads them; a folder seen twice once. A
        # writer's private run folder comes and goes without changing the project.
        files, seen = [], set()
        for folder, folders, names in os.walk(root, followlinks=True):
            real = os.path.realpath(folder)
            if real in seen:
                folders.clear()
                continue
            seen.add(real)
            folders[:] = [name for name in folders if not name.startswith('.crysta-write-')]
            files.extend(Path(folder) / name for name in names)
        files = sorted(path for path in files if path.is_file())
    state = []
    for path in files:
        info = path.stat()
        state.append((str(path), os.path.realpath(path), info.st_size, info.st_mtime_ns))
    # A data file a document links (_data_source.path) is an input too, wherever it is; one that
    # is gone is recorded as gone. Outside the project no lock keeps it still, and a rewrite can
    # keep its size and time, so its bytes are compared too.
    inside = {entry[1] for entry in state}
    for linked in sorted(_linked_data_files(root if root.is_dir() else root.parent, state)):
        real = os.path.realpath(linked)
        if real in inside:
            continue
        try:
            info = Path(linked).stat()
            digest = hashlib.sha256(Path(linked).read_bytes()).hexdigest()
            state.append((linked, real, info.st_size, (info.st_mtime_ns, digest)))
        except OSError:
            state.append((linked, real, -1, -1))
    return tuple(state)


def _cif_value(text: str) -> str:
    """The value a CIF line gives after its name, as the loader reads it.

    A quoted value runs to the quote that ends it (one followed by a blank or the line end), so it
    may hold spaces; an unquoted one is its first word. A comment after the value is left out.
    """
    text = text.strip()
    if not text or text[0] in '#;':
        return ''
    quote = text[0]
    if quote not in '\'"':
        return text.split()[0]
    at = 1
    while (end := text.find(quote, at)) >= 0:
        if end + 1 == len(text) or text[end + 1].isspace():
            return text[1:end]
        at = end + 1
    return text[1:]


def _linked_data_files(root: Path, state: list) -> set[str]:
    """The data files a source state's documents link, resolved as the loader resolves them."""
    linked = set()
    for _, real, *_ in state:
        if not real.lower().endswith(('.edi', '.cif')):
            continue
        try:
            text = Path(real).read_text(encoding='utf-8', errors='replace')
        except OSError:
            continue
        for line in text.splitlines():
            fields = line.split(None, 1)
            if len(fields) == 2 and fields[0].lower() == '_data_source.path':
                value = _cif_value(fields[1])
                if value and value not in {'.', '?'}:
                    declared = Path(value)
                    path = declared if declared.is_absolute() else root.absolute() / declared
                    linked.add(os.path.normpath(str(path)))
    return linked


def _calc_written(args: argparse.Namespace, documents: dict) -> str:
    """What calc's human line says it wrote. A single crystal's intensities are never written."""
    if args.dry:
        return 'the _data_calc series was left unwritten (--dry)'
    return 'the _data_calc series was written back' if documents else 'nothing was written'


def run_calc(args: argparse.Namespace) -> int:
    # The forward-calculation path, through the SAME analysis facade every edi surface uses.
    # The record's numbers are read back from where the facade left the results (each
    # experiment's data.intensity_calc), never computed alongside, so the record and the
    # written series can only describe what the facade actually did.
    started = time.perf_counter()
    folder = Path(_project_folder(args.project))
    # A stopped save leaves the folder's path empty, the project beside it: it comes back before
    # calc takes the source's state, so the load finds what that state describes (ADR-0137).
    if not args.dry:
        _native._recover_project_writes(str(folder))
    # The source's state, the load and the --output copy are taken under one hold of the project's
    # lock, after a stopped writer's leftovers are settled (ADR-0137): no writer runs between them.
    # It is let go before the calculation, which other writers need not wait for.
    held = None if args.dry or not folder.is_dir() else _native._ProjectLock(str(folder))
    try:
        return _run_calc_held(args, started, held)
    finally:
        if held is not None:
            held.__exit__()


def _run_calc_held(args: argparse.Namespace, started: float, held) -> int:
    # The source as calc first saw it, before the load: whatever calc saves is built from it.
    state = () if args.dry else _source_state(args.project)
    texts = {} if args.dry else _document_texts(state)
    project = _open(args, save_output=False)
    output = None if args.dry else getattr(args, 'output', None)
    # Every data block: an experiment of several datasets or banks holds one for each.
    blocks = list(edi._experiments_blocks.__get__(project).values())
    # Every experiment's target is resolved (and refused by name when its name cannot be
    # persisted) BEFORE anything is calculated or written, so a refusal leaves the project
    # tree -- and any path outside it -- unchanged.
    # A single crystal has no _data_calc series: its calculated intensities are reported, not
    # written.
    # With --output only each name's file name is checked here: the copy is made below.
    targets = (
        []
        if args.dry
        else [
            (
                edi._experiment_file(project, experiment.name)
                if output
                else _calc_target(_project_folder(args.project), project, experiment)
            )
            if _has_pattern(experiment)
            else None
            for experiment in blocks
        ]
    )
    read = {} if output or args.dry else _documents_read(args.project, targets, state, texts)
    root = Path(_project_folder(args.project))

    staged = None
    made: list[Path] = []
    published = False
    copying = bool(output) and any(_has_pattern(experiment) for experiment in blocks)
    try:
        if copying:
            # The copy holds the project as loaded, saved from a second read of the source: a save
            # rounds values as it writes them and the saved project takes them back, which must not
            # reach the model calculated here. Both reads saw one state of the source, or calc
            # refuses. The copy goes into a private folder beside --output that becomes --output
            # only once its series are written: a refusal at any point leaves --output as it was.
            staged = _private_folder(output, made)
            copy = edi.Project.load(args.project)
            if _source_state(args.project) != state:
                raise ValueError(f'{args.project} changed while calc read it: run calc again')
            copy._save_as_silent(str(staged))
            # The copy carries the linked data as it is now; a linked file outside the project can
            # change without the lock, so the source is checked once more after the copy.
            if _source_state(args.project) != state:
                raise ValueError(f'{args.project} changed while calc read it: run calc again')
        if held is not None:
            held.__exit__()
        code = _calc(
            args,
            project,
            blocks,
            targets,
            started,
            staged,
            (read, root, _inputs_check(args.project, state, read)),
        )
        published = staged is not None
        return code
    finally:
        if staged is not None and staged.exists():
            shutil.rmtree(staged, ignore_errors=True)
        if not published:
            _remove_made(made)


def _write_series(
    project: edi.Project,
    blocks: list,
    targets: list,
    pending: list,
    staged: Path | None,
    source: tuple[dict[Path, str], Path, object],
) -> dict[Path, str]:
    """Write each experiment document's calculated series, into the staged copy if there is one.

    In place, each document's series go into the text ``read`` holds for it, read with the
    project, and the write refuses a document another writer has changed since, or any other file
    of the project changed since it was read (ADR-0137).
    """
    read, root, unchanged = source
    if staged is not None:
        root = staged
        targets = [
            _calc_target(str(staged), project, experiment) if _has_pattern(experiment) else None
            for experiment in blocks
        ]
        read = {path: path.read_bytes().decode('utf-8') for path in targets if path is not None}
    series: dict[Path, dict[str, tuple]] = {}
    left_out: dict[Path, list[str]] = {}
    for index, name, values in pending:
        series.setdefault(targets[index], {})[name] = values
        # The file has no place to say that a pattern is not physical, so it is not written.
        if blocks[index].data.calculated_not_physical:
            left_out.setdefault(targets[index], []).append(name)
    # Every document is made before any is written, each replaced whole as project output (edi
    # ADR-0039), as the engine's calc does.
    documents = {
        path: edi._with_calculated_series(read[path], banks, left_out.get(path, []))
        for path, banks in series.items()
    }
    banks = [(values, left_out.get(path, [])) for path, values in series.items()]
    # All of them or none: a refused calc leaves every file as it was.
    if documents:
        _output.write_project_files(
            root,
            list(documents.items()),
            newline='',
            based_on=[read[path] for path in documents] if staged is None else None,
            rebase=lambda index, current: edi._with_calculated_series(current, *banks[index]),
            check=unchanged if staged is None else None,
        )
    return documents


def _name_left_out(blocks: list, pending: list, documents: dict[Path, str]) -> dict[Path, str]:
    """Name each experiment whose pattern was not written; the documents that hold a new one."""
    left_out = [name for index, name, _ in pending if blocks[index].data.calculated_not_physical]
    for name in left_out:
        print(
            f"edi calc: the calculated pattern of experiment '{name}' is not physical "
            '(negative surface roughness factor) and was not written to its file',
            file=sys.stderr,
        )
    return {} if len(left_out) == len(pending) else documents


def _background_rows(experiment) -> list[float]:
    """Every number of a background: a point's position or a term's order, then its values."""
    rows = [(row.position, row.parameters) for row in experiment.background]
    rows += [(row.order, row.parameters) for row in experiment.background_terms]
    return [
        number for place, values in rows for number in (place, *(each.value for each in values))
    ]


def _name_estimated(blocks: list, earlier: dict[int, list[float]]) -> None:
    """Say in one line which files keep a background other than the one calc estimated and used."""
    names = [
        f"'{blocks[index].name}'"
        for index, rows in earlier.items()
        if _background_rows(blocks[index]) != rows
    ]
    if names:
        print(
            f'edi calc: {", ".join(names)} calculated with a newly estimated background; '
            f'the {"file keeps its" if len(names) == 1 else "files keep their"} earlier one',
            file=sys.stderr,
        )


def _calc(
    args: argparse.Namespace,
    project: edi.Project,
    blocks: list,
    targets: list,
    started: float,
    staged: Path | None,
    source: tuple[dict[Path, str], Path, object],
) -> int:
    """Calculate, write the series, publish a staged --output copy, and report.

    ``source`` holds the documents as read with the project, by path, the project folder and the
    check its in-place write runs under the project's lock.
    """
    # ADR-0040: an experiment in auto background mode estimates its points or terms first when
    # its data or settings changed. The estimate is used in memory only, as crysta's calc does:
    # calc writes nothing but the calculated series, so authored text in the experiment files
    # stays as it was, and a calc refused later has written nothing. Calc says so at its end.
    earlier = {
        index: _background_rows(experiment)
        for index, experiment in enumerate(blocks)
        if _has_pattern(experiment)
    }
    project.analysis.calculate()
    total_points = 0
    checksum = 0.0
    pending: list[tuple[int, str, tuple]] = []
    for index, experiment in enumerate(blocks):
        if not _has_pattern(experiment):
            calculated = experiment.refln.intensity_calc
            total_points += len(calculated)
            for value in calculated:
                checksum += value
            continue
        calculated = experiment.data.intensity_calc
        total_points += len(calculated)
        # Accumulated value-by-value in experiment order, exactly as crysta's run_calc folds it —
        # per-experiment partial sums would round differently and break byte-comparability.
        # An excluded row has no calculated value.
        for value, status in zip(calculated, experiment.data.calc_status, strict=True):
            if status != 'excl':
                checksum += value
        if not args.dry:
            values = (experiment.data.axis(), calculated)
            pending.append((index, experiment.name, values))
    if staged is None:
        documents = _write_series(project, blocks, targets, pending, staged, source)
    else:
        # The copy keeps its link to a measurement outside the project, which can be replaced
        # while calc runs, out of reach of the project's lock: the source is checked once more
        # after the staged series are written, just before the copy is published, so a copy never
        # pairs these series with another measurement.
        _, root, unchanged = source
        with _native._ProjectLock(str(root)) if root.is_dir() else contextlib.nullcontext():
            documents = _write_series(project, blocks, targets, pending, staged, source)
            unchanged()
            _publish(staged, str(args.output), args.project)
    documents = _name_left_out(blocks, pending, documents)
    _name_estimated(blocks, earlier)
    elapsed_ms = (time.perf_counter() - started) * 1000.0
    verbosity = _VERBOSITY[args.verbosity]
    if getattr(args, 'report', 'machine') == 'human':
        # The human channel, mirroring undo's shape: a readable line, silent at off.
        if verbosity != edi.VerbosityEnum.OFF:
            sys.stdout.write(
                f'Calculated {total_points} point(s) over '
                f'{len(project.experiments)} experiment(s); '
                f'{_calc_written(args, documents)}.\n'
            )
        return 0
    # The engine's own emitter (edi core -> crysta format_fit_report); empty at verbosity off.
    record = edi._calc_report(total_points, checksum, elapsed_ms, verbosity)
    if record:
        print(record, end='')
    return 0


def run_undo(args: argparse.Namespace) -> int:
    # Undo the last fit — restore the persisted start state, clear the snapshot, and save the
    # restored project back unless --dry or the outcome was a no-op (a no-op mutates nothing,
    # byte-identically). The machine record mirrors `crysta undo` byte-for-byte.
    project = _load(args.command, args.project)
    restored, was_no_op = project._undo_fit()
    verbosity = _VERBOSITY[args.verbosity]
    if not args.dry and not was_no_op:
        project._save_silent(args.overwrite)
        if args.report == 'human':
            print(f"Saving project to '{project.location}'")
    if verbosity == edi.VerbosityEnum.OFF:
        return 0
    if args.report == 'machine':
        lines = [
            schema_line(edi.error_report(edi.VerbosityEnum.COMPACT)).removesuffix('\n'),
            'record=undo',
            f'was_no_op={"true" if was_no_op else "false"}',
            f'restored={len(restored)}',
        ]
        if verbosity == edi.VerbosityEnum.FULL:
            lines.extend(f'restored_parameter={name}' for name in restored)
        sys.stdout.write('\n'.join(lines) + '\n')
    elif was_no_op:
        sys.stdout.write('Nothing to undo: no fit state is recorded in this project.\n')
    else:
        sys.stdout.write(f'Restored {len(restored)} parameter(s) to their pre-fit state.\n')
        if verbosity == edi.VerbosityEnum.FULL:
            sys.stdout.write(''.join(f'  {name}\n' for name in restored))
    return 0


def run_collection(args: argparse.Namespace) -> int:
    collection = edi.load_collection(args.source)
    if args.action == 'list':
        for entry in collection.entries:
            if args.kind and entry['kind'] != args.kind:
                continue
            columns = (
                entry['id'],
                entry['kind'],
                entry.get('name', ''),
                entry['files'][0]['path'],
            )
            print('\t'.join(columns))
        return 0
    entry = collection.find(args.id)
    if entry is None:
        print(
            f'edi collection: no entry {args.id!r} in {collection.source or "the given index"}',
            file=sys.stderr,
        )
        return 1
    if args.action == 'find':
        print(json.dumps(entry, ensure_ascii=False, indent=1))
        return 0
    print(collection.fetch(args.id, args.into))
    return 0


def run_downloads(args: argparse.Namespace) -> int:
    if args.command == 'list-data':
        edi.list_data(args.kind, source=args.source)
    elif args.command == 'download-data':
        edi.download_data(
            args.name, args.destination, overwrite=args.overwrite, source=args.source
        )
    elif args.command == 'list-tutorials':
        edi.list_tutorials(source=args.source)
    elif args.command == 'download-tutorial':
        formats = [name for name, chosen in (('ipynb', args.ipynb), ('py', args.py)) if chosen]
        for file_format in formats or ['ipynb']:
            edi.download_tutorial(
                args.name,
                args.destination,
                file_format=file_format,
                overwrite=args.overwrite,
                source=args.source,
            )
    else:
        edi.download_all_tutorials(args.destination, overwrite=args.overwrite, source=args.source)
    return 0


def run_report(args: argparse.Namespace) -> int:
    # The project's own report settings, a flag replacing one for this run only; nothing is
    # written to the project. Save report writes the ticked formats but the PDF, which is the
    # app's.
    project = _load(args.command, args.project)
    if args.check:
        states = project.report.check()
        for name, state in states:
            print(f'{name} {state}')
        return 0 if all(state == 'current' for _name, state in states) else 1
    excluded = [] if args.include_all else args.exclude
    if args.output is not None:
        path = project.report._save_html(
            args.output,
            offline=args.offline,
            x_axis=args.x_axis,
            correlation_threshold=args.correlation_threshold,
            excluded=excluded,
            colour_scheme=args.colour_scheme,
            correlation_experiment=args.correlation_experiment,
        )
        print(f'Wrote {path}')
        return 0
    written = project.report.save(
        offline=args.offline,
        x_axis=args.x_axis,
        correlation_threshold=args.correlation_threshold,
        excluded=excluded,
        colour_scheme=args.colour_scheme,
        correlation_experiment=args.correlation_experiment,
    )
    for path in written:
        print(f'Wrote {path}')
    return 0


def _escape_what_stdout_cannot_write() -> None:
    """Escape a sign that stdout cannot write, as stderr does, instead of failing.

    Redirected output on Windows is in the system's code page. A command that has saved its work
    must not end as failed because that page lacks a sign of a folder's name.
    """
    if isinstance(sys.stdout, io.TextIOWrapper) and sys.stdout.errors == 'strict':
        sys.stdout.reconfigure(errors='backslashreplace')


def main(argv: list[str] | None = None) -> int:
    _escape_what_stdout_cannot_write()
    # Argument parsing is NOT a run: argparse exits on its own for a usage error, and no record is
    # emitted, because nothing was attempted. Everything below has reached the point of
    # attempting a fit, so a failure there yields the minimal error RECORD on stdout — a parser
    # gets a well-formed "this run produced no fit" rather than silence it cannot distinguish
    # from a crash.
    level, argv = take_log_level(list(sys.argv[1:] if argv is None else argv))
    if level not in LOG_LEVELS:
        build_parser().error(f"--log-level: '{level}' is not one of {', '.join(LOG_LEVELS)}")
    edi.set_log_level(level)
    args = build_parser().parse_args(argv)
    if args.command in {'fit', 'calc'}:
        _native._set_engine_threads(args.threads)
        _native._set_scan_workers(getattr(args, 'parallel_fits', 1))
        if getattr(args, 'cores', None) is not None:
            _native._set_cores_for_fitting(args.cores)
    # The commands without a fit record: an error is one stderr line beside the non-zero exit.
    plain = {
        'report': run_report,
        'export': run_export,
        'collection': run_collection,
        'magnetic': run_magnetic,
        'instrument': run_instrument,
        'bonds': run_bonds,
    }
    plain.update(
        dict.fromkeys(
            (
                'list-data',
                'download-data',
                'list-tutorials',
                'download-tutorial',
                'download-all-tutorials',
            ),
            run_downloads,
        )
    )
    if args.command in plain:
        try:
            return plain[args.command](args)
        # RuntimeError: a core refusal without a class of its own (a refused report file).
        except (edi.IoError, ValueError, OSError, RuntimeError) as error:
            print(f'edi {args.command}: {error}', file=sys.stderr)
            return 1
    try:
        if args.command == 'undo':
            return run_undo(args)
        if args.command == 'calc':
            return run_calc(args)
        return run_fit(args)
    except (edi.IoError, ValueError, OSError, RuntimeError) as error:
        # The record is contract content and goes to stdout; the prose explanation is not, and goes
        # to stderr beside the non-zero exit. At --verbosity off the record is empty and nothing is
        # written, exactly as a successful fit prints nothing there.
        record = edi.error_report(_VERBOSITY[args.verbosity])
        if record:
            print(record, end='')
        print(f'edi {args.command}: {error}', file=sys.stderr)
        # An engine refusal keeps its catalogue code, so a script can tell the causes apart. A file
        # refusal (IoError) carries its diagnostics as mappings, an engine one as objects.
        for diagnostic in getattr(error, 'diagnostics', ()):
            code = diagnostic.get('code') if isinstance(diagnostic, dict) else diagnostic.code
            if code:
                print(f'edi {args.command}: {code}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main(sys.argv[1:]))
