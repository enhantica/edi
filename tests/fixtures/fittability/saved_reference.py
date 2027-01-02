"""Freeze main's saved bytes as labelled regression pins, under both s.u. rules."""

import argparse
import hashlib
import importlib
import json
import math
import re
import shlex
import shutil
import subprocess
import tempfile
import textwrap
import warnings
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.fittability.position_spelling import shortest_positions
from tests.fixtures.loop_parameter_ids.historical_bytes import historical_fit_membership
from tests.fixtures.metadata_transition import (
    descent_sources,
    example_comments,
    example_constraints,
    latp_scan,
    scan_links,
    schema_six_inputs,
    yap_padding,
)
from tests.fixtures.metadata_transition.retired_source_fields import saved_absorption
from tests.fixtures.metadata_transition.source_bytes import previous_example_description
from tests.fixtures.metadata_transition.task_inputs import saved_analysis, saved_experiment
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes, prior_digest
from tests.fixtures.project_categories.profile_spelling import historical_fit_profile
from tests.fixtures.project_save import fit_scope, settled_decimals
from tests.fixtures.project_save.authored_values import restore_frozen_spelling
from tests.fixtures.project_save.reference import expected_pair
from tests.fixtures.saved_spelling.reference import decode
from tests.fixtures.stop_defaults import example_inputs
from tests.fixtures.table_display.metadata_bytes import record_spans, records
from tools.testing.project_fixtures import fixed_source_path, recorded_source_path

ROOT = Path(__file__).resolve().parents[3]
# The archived single-crystal input frees the linked scale and the domain radius.
FITTED_NAMES = frozenset({
    'experiment.linked_structure.structure.scale',
    'experiment.extinction.domain_radius',
})

FRACTIONS = json.loads(Path(__file__).with_name('weight-fraction-tokens.json').read_text())[
    'files'
]
# The beer project's neutron bank: its two scales are fixed in the file and freed by their group.
FREED_BY_SHARING = 'd5efbc12f8dd6625c975f6d11361ff4d4dc1eafca415007f3361e0acf86d492b'


def staged(source, target, rule, *, link_data=False, hold_scan=True):
    target.mkdir(parents=True)
    for child in source.iterdir():
        if child.name == '__pycache__':
            continue
        if link_data and child.name in {'experiments', 'structures'}:
            (target / child.name).symlink_to(child.resolve(), target_is_directory=True)
        elif child.name != 'project.edi':
            shutil.copytree(
                child,
                target / child.name,
                symlinks=True,
                ignore=shutil.ignore_patterns('__pycache__'),
            ) if child.is_dir() else shutil.copy2(child, target / child.name)
    if hold_scan:
        scan_links.held_project(source, target)
    analysis = target / 'analysis/analysis.edi'
    if analysis.is_file() and source.is_relative_to(ROOT):
        name = recorded_source_path((source / 'analysis/analysis.edi').relative_to(ROOT))
        # Both BEER writer pins already cover the current Shared relations.
        # The older descriptive-input witnesses still use the archival projection.
        if name != example_inputs.BEER_ANALYSIS:
            data = analysis.read_bytes()
            if name in example_inputs.rows():
                prior = schema_six_inputs.previous_bytes(name, data)
                views = (prior, historical_fit_profile(data))
                if any(example_inputs.composed_bytes(name, view) != view for view in views):
                    assert not re.search(rb'(?m)^_minimizer\.max_iterations\s', data), (
                        'The exact modern input omits the independently archived default budget'
                    )
                    data += b'\n_minimizer.max_iterations 1000\n'
            analysis.write_bytes(data)
    record = (
        (source / 'project.edi').read_text()
        if (source / 'project.edi').is_file()
        else '_edi.schema_version 3\n'
    )
    record = re.sub(r'(?m)^_su_format.rule\s+[^\n]*\n?', '', record)
    (target / 'project.edi').write_text(
        record + '\n_su_format.rule ' + rule + '\n', encoding='utf-8', newline='\n'
    )
    return target


def historical_project_title(data, expected, source):
    source_row = Path(source) / 'project.edi'
    source_text = source_row.read_bytes() if source_row.is_file() else b''
    title = re.search(rb'(?im)^_metadata\.title(?:[ \t]+([^\r\n]+))?\r?$', source_text)
    if title and (title[1] is None or title[1].strip() not in {b'?', b'.'}):
        return data
    unspecified = rb'(?m)^(_metadata\.title[ \t]+)\?$'
    assert len(re.findall(unspecified, data)) == 1, (
        'An input without a title saves exactly one missing title marker (ADR-0017)'
    )
    if prior_digest(data, expected, name='project.edi') == expected:
        return data
    # The old default is restored only for comparison with the complete immutable record hash.
    return re.sub(unspecified, rb'\1"Untitled Project"', data, count=1)


def without_kept_mark(data, source):
    """Check that a metadata line with a bare `.` is saved as it stood, then pad it as before."""
    source_row = Path(source) / 'project.edi'
    given = source_row.read_bytes() if source_row.is_file() else b''
    for tag in re.findall(rb'(?m)^(_metadata\.\w+)[ \t]+\.[ \t]*$', given):
        line = re.search(rb'(?m)^' + re.escape(tag) + rb'[ \t]+\.[ \t]*$', given)[0]
        # Before: the save wrote the line anew, its value in the common column.
        # After: the line stays (ADR-0048).
        assert re.findall(rb'(?m)^' + re.escape(tag) + rb'\b[^\n]*$', data) == [line], (
            'A metadata line that says not applicable is saved as it stands in the file'
        )
        data = data.replace(line, tag.ljust(27) + b'.')
    return data


def description_record(tag, value):
    """Render the immutable single-paragraph example text, folded as crysta folds it."""
    value_bytes = value.encode()
    if len(tag) + 3 + len(value_bytes) <= 80:
        return tag.ljust(26) + b' "' + value_bytes + b'"\n'
    # The column limit applies to the UTF-8 bytes.
    folded = textwrap.fill(value_bytes.decode('latin1'), width=80).encode('latin1')
    return tag + b'\n;\n' + folded + b'\n;\n'


def folded_by_bytes(data):
    """Fold a description as before 2026-12-24, when the 80 columns counted bytes."""
    field = '_metadata.description'
    spans = tuple(record_spans(data, {field}))
    if len(spans) != 1:
        return data
    _, value, start, end = spans[0]
    tag = field.encode()
    lines = data.splitlines(keepends=True)
    by_characters = tag + b'\n;\n' + textwrap.fill(value, width=80).encode() + b'\n;\n'
    if b''.join(lines[start:end]) != by_characters:
        return data
    return b''.join([*lines[:start], description_record(tag, value), *lines[end:]])


def historical_saved_description(data, source):
    data = folded_by_bytes(data)
    path = Path(source) / 'project.edi'
    if not path.is_file():
        return data
    live = path.read_bytes()
    recent = example_constraints.previous_content(live)
    data = earlier_description(data, live, recent)
    data = example_comments.saved_content(data, recent)
    current = example_comments.previous_content(recent)
    return earlier_description(data, current, previous_example_description(current))


def earlier_description(data, current, previous):
    """Put the description of an earlier project file in place of the saved one of a later file."""
    if current == previous:
        return data
    field = '_metadata.description'
    (span,) = tuple(record_spans(data, {field}))
    _, actual, start, end = span
    expected = records(current, {field})[field]
    lines = data.splitlines(keepends=True)
    tag = field.encode()
    written = b''.join(lines[start:end])
    assert actual == expected and written == description_record(tag, expected), (
        'Save must keep the exact authorized example description with its canonical spelling'
    )
    old = records(previous, {field})[field]
    return b''.join([*lines[:start], description_record(tag, old), *lines[end:]])


def saved_files(root, source, order_reference):
    """Check grouped output layout before observing its historical per-bank payloads."""
    source = Path(source) if source is not None else None
    packed = experiment_blocks.packed_experiment(source) if source is not None else None
    if packed is None or order_reference is None:
        for path in sorted(root.rglob('*')):
            if path.is_file():
                yield path.relative_to(root).as_posix(), path.read_bytes()
        return
    relative_pack = packed.relative_to(source)
    current = root / relative_pack
    assert current.is_file() and not current.is_symlink(), (
        'Save must retain the grouped experiment as one physical file'
    )
    source_banks = experiment_blocks.unpack(packed.read_bytes())
    saved_banks = experiment_blocks.unpack(native_edi_bytes(current.read_bytes()))
    assert tuple(saved_banks) == tuple(source_banks), (
        'Save retains every bank identity in source order'
    )
    for name, block in saved_banks.items():
        relative_bank = relative_pack.with_name(name + '.edi')
        assert not (root / relative_bank).exists(), (
            'Save must not emit a separate copy of a grouped bank'
        )
        yield relative_bank.as_posix(), experiment_blocks.historical_bank_bytes(block, packed.stem)
    for path in sorted(root.rglob('*')):
        if path.is_file() and path != current:
            yield path.relative_to(root).as_posix(), path.read_bytes()


def exact_weight_fractions(content, digest):
    """Put back the exact fractions a pinned file holds in place of their rounded form."""
    record = FRACTIONS.get(digest)
    if record is None:
        return content
    rows = re.search(rb'(?m)^_linked_structure\.weight_fraction\n((?:\S+ \S+ \S+\n)+)', content)
    saved = [row.split() for row in rows[1].splitlines()]
    assert len(saved) == len(record['exact']), 'Each linked phase has its pinned fraction'
    for row, token in zip(saved, record['exact'], strict=True):
        exact = [float(part) for part in token.removesuffix(')').split('(')]
        assert decode(row[2].decode()) == expected_pair(*exact, record['rule']), (
            'The IUCr rule: a saved weight fraction is the pinned one rounded to its s.u.'
        )
        row[2] = token.encode()
    lines = b''.join(b' '.join(row) + b'\n' for row in saved)
    return content[: rows.start(1)] + lines + content[rows.end(1) :]


def zero_of_fixed_scales(content):
    """Put back the zero s.u. a fixed scale got when sharing freed it (ADR-0152 gives it none)."""
    return re.sub(rb'(?m)^(ferrite 400|austenite 100)\(\) ', rb'\1(0) ', content)


def earlier_spellings(content, relative, pinned):
    yield content
    if not (relative.startswith('experiments/') and relative.endswith('.edi')):
        return
    # The pins hold each measured position with its shortest digits.
    content = exact_weight_fractions(shortest_positions(content), pinned)
    yield content
    if pinned == FREED_BY_SHARING:
        yield zero_of_fixed_scales(content)


def pinned_digest(content, relative, pinned):
    if pinned is None:
        return hashlib.sha256(content).hexdigest()
    for view in earlier_spellings(content, relative, pinned):
        digest = prior_digest(view, pinned, name=relative, historical_profile=True)
        if digest == pinned:
            break
    return digest


def authored_digest(content, relative, pinned, source):
    digest = pinned_digest(content, relative, pinned)
    if (
        pinned is None
        or digest == pinned
        or source is None
        or not relative.startswith(('structures/', 'experiments/'))
        or not relative.endswith('.edi')
    ):
        return digest
    original = scan_links.source_file(Path(source) / relative)
    try:
        given = experiment_blocks.read_source(original)
    except FileNotFoundError:
        return digest
    earlier = restore_frozen_spelling(content, given)
    return pinned_digest(earlier, relative, pinned)


def normalized_saved_files(root, *, order_reference=None, source=None, fitted_ids=frozenset()):
    """Apply the existing checked historical projections before inspecting any hashes."""
    for relative, raw in saved_files(root, source, order_reference):
        content = raw
        if relative.endswith('.edi'):
            content = native_edi_bytes(content)
        if relative == 'project.edi':
            content = re.sub(
                rb'(?m)^(_metadata\.(?:created|last_modified)[ \t]+)[^\r\n]+',
                rb'\1<CLOCK>',
                content,
            )
            if order_reference is not None and source is not None:
                content = without_kept_mark(content, source)
                content = historical_project_title(content, order_reference[relative], source)
                content = historical_saved_description(content, source)
        if relative == 'analysis/analysis.edi':
            if order_reference is not None:
                assert source is not None, 'Saved-byte stop-rule checks require the original input'
                # The archived bytes are older than the item. A fit made here is a single fit.
                scope = 'single' if fitted_ids else fit_scope.recorded(source)
                content = fit_scope.without_scope(content, scope)
                content = saved_analysis(
                    historical_fit_membership(content, fitted_ids=fitted_ids), source
                )
                content = historical_fit_profile(content)
                if Path(source).parent.name in descent_sources.CASES:
                    content = descent_sources.before_rename(content)
            content = re.sub(
                rb'(?m)^(_fit_result.fitting_time[ \t]+)[^\r\n]+', rb'\1<CLOCK>', content
            )
        if relative == 'README.md' and source is not None and Path(source).is_relative_to(ROOT):
            name = recorded_source_path((Path(source) / relative).relative_to(ROOT))
            content = schema_six_inputs.previous_bytes(name, content)
        if (
            order_reference is not None
            and source is not None
            and relative.startswith('experiments/')
        ):
            origin = scan_links.source_file(Path(source) / relative)
            if origin.is_relative_to(ROOT):
                source_name = recorded_source_path(origin.relative_to(ROOT))
                content = example_constraints.held_again(
                    content, experiment_blocks.read_source(origin)
                )
                if source_name == latp_scan.EXPERIMENT.as_posix():
                    content = latp_scan.saved_experiment(content)
                if source_name == yap_padding.EXPERIMENT:
                    content = yap_padding.restore_saved(content)
            content = saved_experiment(content, origin)
            content = saved_absorption(content, origin)
        yield relative, content


def fingerprints(root, *, order_reference=None, source=None, fitted_ids=frozenset()):
    return {
        relative: authored_digest(content, relative, (order_reference or {}).get(relative), source)
        for relative, content in normalized_saved_files(
            root, order_reference=order_reference, source=source, fitted_ids=fitted_ids
        )
    }


def sources(root):
    tracked = (
        subprocess
        .check_output([shutil.which('git'), 'ls-files', '-z'], cwd=root)
        .decode()
        .split('\0')
    )
    folders = {name.rsplit('/structures/', 1)[0] for name in tracked if '/structures/' in name}
    folders.update(str(Path(name).parent) for name in tracked if name.endswith('/project.edi'))
    return sorted(
        name
        for name in folders
        if (root / name / 'experiments').is_dir() and (root / name / 'structures').is_dir()
    )


def snapshot(api, source, scratch, rule, *, order_reference=None):
    # The archived save comparison checks that LATP keeps its collection link.
    linked_scan = (
        source
        in {
            ROOT / latp_scan.CASE / 'project',
            ROOT / fixed_source_path(latp_scan.CASE) / 'project',
        }
        and order_reference is not None
    )
    with warnings.catch_warnings(record=True) as notes:
        warnings.simplefilter('always')
        project = api.Project.load(
            staged(source, scratch / 'input', rule, hold_scan=not linked_scan)
        )
    if any('dependent_free_ignored' in str(note.message) for note in notes):
        message = 'The input marks a dependent free'
        raise ValueError(message)
    for parameter in project.parameters:
        if parameter.free and parameter.name in {
            'crystal_radius',
            'asym_bb_limit',
            'calib_d_to_tof_reciprocal',
        }:
            message = 'The input marks a descriptor or unsupported derivative free'
            raise ValueError(message)
    project.save_as(scratch / 'saved')
    settled_decimals.restore(scratch / 'saved')
    saved = scratch / 'saved'
    result = fingerprints(saved, order_reference=order_reference, source=source)
    if linked_scan:
        assert not (saved / latp_scan.SCAN_DIR).exists(), (
            'Saving the linked LATP scan must keep its members out of the project'
        )
        result.update(
            ((latp_scan.SCAN_DIR / member.name).as_posix(), latp_scan.digest(member.read_bytes()))
            for member in latp_scan.members()
        )
    return result


def fit_snapshot(api, source, scratch, rule, *, order_reference=None, observed=None):
    project = api.Project.load(staged(source, scratch / 'input', rule, link_data=True))
    project.analysis.descent = 'ladder'
    project.analysis.stop_rules = 'chi_square_change'
    result = project.analysis.fit()
    if observed is not None:
        observed.update(
            descent=project.analysis.descent,
            stop_rules=project.analysis.stop_rules,
            iterations=result.iterations,
            stopping_rule=result.stopping_rule,
            stopping_value=result.stopping_value,
            last_shift_su=result.last_shift_su,
        )
    radius = project.experiments[0].extinction.crystal_radius
    if not radius.user_constrained or radius.uncertainty <= 0:
        message = 'The fitted dependent crystal radius must carry a propagated uncertainty'
        raise ValueError(message)
    project.save_as(scratch / 'saved')
    settled_decimals.restore(scratch / 'saved')
    return fingerprints(
        scratch / 'saved',
        order_reference=order_reference,
        source=source,
        fitted_ids=FITTED_NAMES,
    )


def historical_solver_record(data, observed):
    """Check newer solver diagnostics before comparing every older saved-record byte."""
    assert observed['descent'] == 'ladder' and observed['stop_rules'] == 'chi_square_change'
    assert observed['stopping_rule'] == 'chi_square_change'

    def scalar(field):
        pattern = rb'(?m)^' + re.escape(field.encode()) + rb'[ \t]+([^\r\n]+)\r?\n'
        values = re.findall(pattern, data)
        assert len(values) == 1, 'The historical solver record requires one scalar: ' + field
        tokens = shlex.split(values[0].decode('utf-8'))
        assert len(tokens) == 1
        return pattern, tokens[0]

    assert scalar('_fit_result.descent')[1] == observed['descent']
    assert scalar('_fit_result.iterations')[1] == str(observed['iterations'])
    removed = []
    for field, expected in (
        ('_minimizer.descent', 'ladder'),
        ('_minimizer.stop_rules', 'chi_square_change'),
        ('_fit_result.stopping_rule', observed['stopping_rule']),
    ):
        pattern, value = scalar(field)
        assert value == expected, 'The saved historical solver conditions must match the real fit'
        removed.append(pattern)
    for name in ('stopping_value', 'last_shift_su'):
        pattern, value = scalar('_fit_result.' + name)
        actual, expected = float(value), observed[name]
        assert math.isfinite(actual) and math.isfinite(expected)
        assert actual >= 0 and expected >= 0
        assert math.isclose(actual, expected, rel_tol=5e-5, abs_tol=0), (
            'The saved stop diagnostic retains its actual live value at serialization precision'
        )
        removed.append(pattern)
    for pattern in removed:
        data = re.sub(pattern, b'', data)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--api', required=True, choices=['crysta', 'edi'])
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--baseline-revision', default='HEAD')
    parser.add_argument('--inventory', type=Path)
    parser.add_argument('--corpus-root', type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    api = importlib.import_module(args.api)
    revision = subprocess.check_output(
        [shutil.which('git'), 'rev-parse', args.baseline_revision], cwd=root, text=True
    ).strip()
    subprocess.run(
        [shutil.which('git'), 'merge-base', '--is-ancestor', revision, 'origin/main'],
        cwd=root,
        check=True,
    )
    record = {
        'kind': 'regression pin from main',
        'source_commit': revision,
        'normalization': ['metadata.created', 'metadata.last_modified', 'fit_result.fitting_time'],
        'projects': {},
        'excluded': {},
    }
    inventory = json.loads(args.inventory.read_text()) if args.inventory else None
    if inventory:
        record['excluded'].update(inventory['excluded'])
    for name in inventory['projects'] if inventory else sources(root):
        values = {}
        if not (root / name).is_dir():
            record['excluded'][name] = 'Removed from the main project corpus'
            continue
        try:
            for rule in ('iucr_19', 'iucr_99'):
                with tempfile.TemporaryDirectory() as folder:
                    values[rule] = snapshot(api, root / name, Path(folder), rule)
        except (ValueError, RuntimeError, OSError) as error:
            if inventory:
                raise
            record['excluded'][name] = (
                type(error).__name__
                + ': '
                + re.sub(r'/[^ \n:]+', '<path>', str(error).splitlines()[0])
            )
        else:
            record['projects'][name] = values
        print(name, 'saved' if name in record['projects'] else 'excluded', flush=True)
    record['fit_projects'] = {}
    case = 'docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction/project'
    record['fit_projects'][case] = {}
    record['fitted_tokens'] = {}
    fit_source = args.corpus_root / 'single-crystal-page-cwl-tbti-isotropic-extinction/project'
    for rule in ('iucr_19', 'iucr_99'):
        with tempfile.TemporaryDirectory() as folder:
            scratch = Path(folder)
            record['fit_projects'][case][rule] = fit_snapshot(api, fit_source, scratch, rule)
            rows = {}
            for relative in ('analysis/analysis.edi', 'experiments/experiment.edi'):
                rows[relative] = [
                    line
                    for line in (scratch / 'saved' / relative).read_text().splitlines()
                    if not line.startswith('_fit_result.fitting_time ')
                    and line.startswith((
                        '_fit_result.',
                        'experiment 220 ',
                        '1 deterministic ',
                        '_extinction.domain_radius ',
                        '_extinction.crystal_radius ',
                        'structure ',
                    ))
                ]
            record['fitted_tokens'][rule] = rows
    args.output.write_text(json.dumps(record, indent=2, sort_keys=True) + '\n', newline='\n')


if __name__ == '__main__':
    main()
