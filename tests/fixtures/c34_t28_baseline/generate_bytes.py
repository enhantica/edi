"""Capture pre-move serialization regression pins; never a physics oracle.

Run this visible generator with the baseline build and --record. The source
closure must still equal BASE; a changed implementation cannot bless new bytes.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib
import io
import json
import re
import shutil
import stat
import subprocess
import tarfile
import tempfile
import zipfile
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.c34_t28_baseline.closure import require_baseline_closure
from tests.fixtures.cwl_family.historical import current_tokens, original_tokens
from tests.fixtures.excluded_display.historical_bytes import historical_excluded_bytes
from tests.fixtures.fitting_modes.historical_bytes import historical_analysis
from tests.fixtures.metadata_transition import descent_sources, retired_source_fields
from tests.fixtures.metadata_transition.shared_taurine import previous_bytes as previous_shared
from tests.fixtures.metadata_transition.source_bytes import (
    previous_content,
    previous_example_description,
)
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes, prior_digest
from tests.fixtures.project_save import settled_decimals
from tests.fixtures.report_units.iucr_reference import without_default_rule
from tools.testing.project_fixtures import FIXTURES, recorded_source_path

ROOT = Path(__file__).resolve().parents[3]
BASE = 'f3ea7afea400639f2a66d6acb8d922163f1ef128'
PACKAGE = 'edi'


def corpus_root(root=ROOT):
    if PACKAGE == 'crysta':
        return root / 'tests/fitting'
    # Before: the suite's shared mutable fit scratch was treated as committed
    # input. After: bind to the pristine source of edi's linked SDK. observe()
    # and the freshness vehicle copy it privately; all immutable pins stay.
    from tests.conftest import crysta_reference_source  # noqa: PLC0415

    return crysta_reference_source() / 'tests/fitting'


def inputs(root=ROOT):
    sources = {}
    fixed = root / FIXTURES
    for path in sorted(fixed.glob('*/project/project.edi')):
        sources['repo:' + recorded_source_path(path.parent.relative_to(root))] = path.parent
    for folder in sorted((root / 'docs/user').iterdir()):
        if folder.name != 'cli' and folder.is_dir():
            for path in sorted(folder.rglob('project.edi')):
                sources['repo:' + path.parent.relative_to(root).as_posix()] = path.parent
    for path in sorted(corpus_root(root).glob('*/project')):
        if path.is_dir() and (path / 'structures').is_dir() and (path / 'experiments').is_dir():
            sources['corpus:' + path.relative_to(corpus_root(root)).as_posix()] = path
    if PACKAGE == 'crysta':
        prior = root / 'tests/fixtures/c34_t26_diffraction_lib'
        for group in ('inputs', 'calculated'):
            for path in sorted((prior / group).glob('*/project.edi')):
                sources['repo:' + path.parent.relative_to(root).as_posix()] = path.parent
    return sources


def hashes(directory, *, excluded=False, order_reference=None, historical_banks=False):
    result = {}
    packed = experiment_blocks.packed_experiment(directory) if historical_banks else None
    files = (
        experiment_blocks.source_files(directory)
        if packed is not None
        else (path for path in directory.rglob('*') if path.is_file())
    )
    for path in sorted(files):
        name = path.relative_to(directory).as_posix()
        if packed is not None and path.parent == packed.parent and path.suffix == '.edi':
            data = retired_source_fields.previous_live_bytes(
                recorded_source_path(path.relative_to(ROOT)),
                previous_example_description(experiment_blocks.read_source(path)),
            )
        else:
            data = path.read_bytes()
        if packed is not None:
            data = descent_sources.previous_content(data)
            data = previous_shared(recorded_source_path(path.relative_to(ROOT)), data)
        data = previous_content(data)
        data = original_tokens(historical_excluded_bytes(name, data) if excluded else data)
        result[name] = (
            prior_digest(data, order_reference[name], name=name, historical_profile=True)
            if order_reference is not None and name in order_reference
            else hashlib.sha256(data).hexdigest()
        )
    return result


def committed_input(source, destination, revision=None):
    """Materialize retained historical inputs, or an explicit live Git revision."""
    relative = recorded_source_path(source.relative_to(ROOT))
    destination.mkdir(parents=True)
    if revision is None:
        reference = ROOT / 'tests/fixtures/e04_t12_public_release/history'
        pins = json.loads((reference / 'manifest.json').read_text())['input']
        with zipfile.ZipFile(reference / 'input.zip') as archive:
            names = [name for name in pins if name.startswith(relative + '/')]
            if not names:
                raise ValueError('retained historical input is absent: ' + relative)
            for name in names:
                data = archive.read(name)
                if hashlib.sha256(data).hexdigest() != pins[name]:
                    raise ValueError('retained input bytes differ from the historical pin')
                target = destination / name.removeprefix(relative + '/')
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(current_tokens(data))
    else:
        payload = subprocess.check_output([
            'git',
            '-C',
            str(ROOT),
            'archive',
            revision + ':' + relative,
        ])
        with tarfile.open(fileobj=io.BytesIO(payload)) as archive:
            archive.extractall(destination, filter='data')
    return destination


#  at independently merged crysta main cf5d5253 changed exactly these
# six inputs from cryspy to crysta; every other input byte keeps its old hash.
CALCULATOR_INPUTS = {
    'corpus:cosio-d20-s1/project': ('experiments/d20.edi',),
    'corpus:cosio-d20-s4/project': ('experiments/d20.edi',),
    'corpus:ncaf-wish-2bank-s3/project': ('experiments/wish_4_7.edi', 'experiments/wish_5_6.edi'),
    'corpus:si-sepd-s2/project': ('experiments/sepd.edi',),
    'corpus:si-sepd-s5/project': ('experiments/sepd.edi',),
}


def legacy_input_hashes(directory, case, *, excluded=False):
    result = hashes(directory, excluded=excluded)
    for name in CALCULATOR_INPUTS.get(case, ()):
        contents = (directory / name).read_bytes()
        declaration = b'_calculator.type crysta\n'
        assert contents.count(declaration) == 1, (
            ' I22 inherited seed change is exactly one supported calculator declaration'
        )
        assert len(re.findall(rb'(?m)^_calculator\.', contents)) == 1, (
            ' I22 no additional seed calculator field may escape the input oracle'
        )
        old = original_tokens(
            historical_excluded_bytes(name, contents) if excluded else contents
        ).replace(declaration, b'_calculator.type cryspy\n', 1)
        result[name] = hashlib.sha256(old).hexdigest()
    return result


def without_saved_calculator(name, contents, *, excluded=False):
    if name.endswith('.edi'):
        contents = native_edi_bytes(contents)
    if excluded:
        contents = historical_excluded_bytes(name, contents, saved_precision=True)
    # Exact canonical block from 's independent CIF contract and retained
    # main-tree byte witness; this is not a new engine-output regression pin.
    if not (name.startswith('experiments/') and name.endswith('.edi')):
        return without_default_rule(name, contents)
    declaration = b'_calculator.type crysta\n\n'
    assert contents.count(declaration) == 1, (
        ' I22 each saved experiment has exactly one canonical calculator block'
    )
    assert len(re.findall(rb'(?m)^_calculator\.', contents)) == 1, (
        ' I22 no additional saved calculator field may escape the output oracle'
    )
    return original_tokens(contents.replace(declaration, b'', 1))


def saved_hashes(directory, *, excluded=False, order_reference=None):
    result = {}
    for p in sorted(directory.rglob('*')):
        if p.is_file():
            name = p.relative_to(directory).as_posix()
            data = without_saved_calculator(name, p.read_bytes(), excluded=excluded)
            result[name] = (
                hashlib.sha256(data).hexdigest()
                if order_reference is None
                else prior_digest(
                    data, order_reference.get(name), name=name, historical_profile=True
                )
            )
    return result


def raw_source_inventory(source):
    if not source.exists() and not source.is_symlink():
        return None
    entries = {}
    for path in (source, *source.rglob('*')):
        kind = stat.S_IFMT(path.lstat().st_mode)
        content = None
        if kind == stat.S_IFREG:
            content = hashlib.sha256(path.read_bytes()).hexdigest()
        elif kind == stat.S_IFLNK:
            content = path.readlink()
        entries[path.relative_to(source).as_posix()] = (kind, content)
    return entries


def save_as_preserving_source(project, source, destination):
    before = raw_source_inventory(source)
    try:
        project.save_as(destination)
    finally:
        after = raw_source_inventory(source)
        assert (after is None) == (before is None), (
            f'Save As to {destination.name} changed whether the loaded source exists: {source}'
        )
        before, after = before or {}, after or {}
        changed = sorted(
            name for name in before.keys() | after.keys() if before.get(name) != after.get(name)
        )
        assert not changed, f'Save As to {destination.name} changed loaded source paths: {changed}'


def observe(
    source, destination, *, calculator=False, historical_weights=False, retain_files=False
):
    package = importlib.import_module(PACKAGE)
    # Drive the real loader with prescribed metadata, not a masked save output.
    # last_modified advances from this future input by exactly one second.
    with tempfile.TemporaryDirectory() as temporary:
        controlled = Path(temporary) / 'input'
        shutil.copytree(source, controlled)
        project_file = controlled / 'project.edi'
        text = (
            project_file.read_text()
            if project_file.is_file()
            else '_edi.schema_version 3\n_metadata.name untitled_project\n'
        )
        for name, value in (
            ('created', '01 Jan 2099 00:00:00'),
            ('last_modified', '01 Jan 2099 00:00:01'),
        ):
            line = f'_metadata.{name} "{value}"'
            pattern = rf'(?m)^_metadata\.{name}[^\n]*$'
            if re.search(pattern, text):
                text = re.sub(pattern, line, text)
            else:
                text += '\n' + line + '\n'
        project_file.write_text(text)
        project = package.Project.load(controlled)
        if retain_files:
            save_as_preserving_source(project, controlled, destination)
        else:
            # The historical pins were captured without an on-disk source. Exercise the
            # live-source boundary first, then replay the pin with an independent load.
            save_as_preserving_source(project, controlled, controlled.with_name('live-save'))
            project = package.Project.load(controlled)
            shutil.rmtree(controlled)
            save_as_preserving_source(project, controlled, destination)
    settled_decimals.restore(destination)
    if historical_weights:
        return {
            p.relative_to(destination).as_posix(): hashlib.sha256(
                without_saved_calculator(p.relative_to(destination).as_posix(), data)
                if calculator
                else original_tokens(data)
            ).hexdigest()
            for p in sorted(destination.rglob('*'))
            if p.is_file()
            for data in [
                historical_analysis(source, p.read_bytes())
                if p.relative_to(destination).as_posix() == 'analysis/analysis.edi'
                else p.read_bytes()
            ]
        }
    return saved_hashes(destination) if calculator else hashes(destination)


def rebuild_latp_fixed_point():
    source = ROOT / 'tests/fixtures/projects/pd-xray-cwl_latp_scan-4f/project'
    destination = Path(__file__).with_name('saved-bytes.json')
    retained = json.loads(destination.read_text())
    row = retained['post_feature_fixed_points'][
        'repo:' + recorded_source_path(source.relative_to(ROOT))
    ]
    if 'prior_input_sha256' in row:
        raise ValueError('the rebuilt LATP input was already recorded')
    row['prior_input_sha256'] = row['input_sha256']
    row['input_sha256'] = hashes(source)
    row['source'] = 'ADR-0048 rebuilt four-pattern verification input; BM01 at ESRF'
    destination.write_text(json.dumps(retained, indent=2, sort_keys=True) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', action='store_true')
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument('--add-fixed-point', metavar='PROJECT_ID')
    selection.add_argument('--add-corpus-fixed-point', metavar='CASE_ID')
    selection.add_argument('--rebuild-latp-fixed-point', action='store_true')
    parser.add_argument('--source-root', type=Path, default=ROOT)
    args = parser.parse_args()
    if args.rebuild_latp_fixed_point:
        if args.record:
            parser.error('a rebuilt input cannot regenerate historical output pins')
        rebuild_latp_fixed_point()
        return
    if args.add_fixed_point or args.add_corpus_fixed_point:
        if args.record:
            parser.error('a new-project invariant cannot regenerate historical save pins')
        identity = args.add_fixed_point or args.add_corpus_fixed_point
        source = (
            (ROOT / 'docs/user/cli' if args.add_fixed_point else corpus_root())
            / identity
            / 'project'
        )
        if not re.fullmatch(r'[a-z0-9_-]+', identity) or not source.is_dir():
            parser.error('fixed-point addition requires an existing CLI project')
        destination = Path(__file__).with_name('saved-bytes.json')
        retained = json.loads(destination.read_text())
        case = (
            ('repo:' + recorded_source_path(source.relative_to(ROOT)))
            if args.add_fixed_point
            else 'corpus:' + source.relative_to(corpus_root()).as_posix()
        )
        additions = retained.setdefault('post_feature_fixed_points', {})
        if case in retained['cases'] or case in additions:
            parser.error('a new-project invariant cannot replace any existing byte witness')
        additions[case] = {
            'kind': 'input-text hashes and second-save fixed-point invariant; no output pin',
            'input_sha256': hashes(source),
        }
        destination.write_text(json.dumps(retained, indent=2, sort_keys=True) + '\n')
        return
    if not args.record:
        parser.error('choose --record or --add-fixed-point')
    root = args.source_root.resolve()
    executable = shutil.which('git')
    if not executable:
        parser.error('real Git is required to establish the baseline source closure')
    require_baseline_closure(root)
    package = importlib.import_module(PACKAGE)
    if not Path(package.__file__).resolve().is_relative_to(root):
        parser.error('the imported pre-move package must resolve inside its source checkout')
    inventory = inputs(root)
    if not inventory or not any(name.startswith('corpus:') for name in inventory):
        message = 'the declared CLI/corpus inputs must resolve before capture'
        raise SystemExit(message)
    result = {'kind': 'pre-move serialization regression pin', 'source_commit': BASE, 'cases': {}}
    with tempfile.TemporaryDirectory() as temporary:
        for index, (name, source) in enumerate(inventory.items()):
            result['cases'][name] = {
                'input_sha256': hashes(source),
                'saved_sha256': observe(source, Path(temporary) / str(index)),
            }
            print('captured', name, flush=True)
    destination = Path(__file__).with_name('saved-bytes.json')
    destination.write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
    print('recorded', len(result['cases']), 'projects at', BASE, flush=True)


if __name__ == '__main__':
    main()
