# SPDX-License-Identifier: BSD-3-Clause
"""The fixed cases remain usable when the release examples change."""

import hashlib
import json
import os
import re
import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.scan_app.build_probe import fingerprint
from tests.fixtures.scan_timing.contract import source_hashes
from tools.checks import cli_projects
from tools.testing.live_example_guard import LiveExampleAccessError
from tools.testing.project_fixtures import (
    APP_DIR,
    CLI_DIR,
    FIXTURES,
    ROOT,
    fixture_case,
    fixture_manifest,
    fixture_project,
    live_case,
)

CASE = 'pd-neut-cwl_lbco-hrpt'


SOURCE_TYPES = {
    '.c',
    '.cc',
    '.cpp',
    '.cxx',
    '.h',
    '.hh',
    '.hpp',
    '.hxx',
    '.inc',
    '.inl',
    '.ipp',
    '.tpp',
    '.js',
    '.mjs',
    '.qml',
}
RESOLVERS = {
    'tests/fixtures/projects/ExampleRoots.js',
    'tests/unit/app/ExampleProjects.js',
    'tests/fixtures/projects/example_roots.hpp',
}
LIVE_SOURCE = re.compile(
    rf'{APP_DIR.as_posix()}|{CLI_DIR.as_posix()}|\b(?:liveApp|liveCli)\(|::live_(?:app|cli)\b|\b(?:openPublished|open_published)\s*\('
)
LIVE_MARKER = re.compile(r'^[ \t]*//[ \t]*live_examples:[ \t]*\S', re.MULTILINE)


def _unmarked_native_sources(root):
    for folder in ('tests', 'app/tests'):
        for path in (root / folder).rglob('*'):
            if path.suffix not in SOURCE_TYPES or path.relative_to(root).as_posix() in RESOLVERS:
                continue
            source = path.read_text(encoding='utf-8')
            if LIVE_SOURCE.search(source) and not LIVE_MARKER.search(source):
                yield path.relative_to(root).as_posix()


def test_fixed_snapshot_matches_its_manifest(tmp_path):
    assert not (sources := sorted(_unmarked_native_sources(ROOT))), (
        'Native test sources use the example resolver and declare each live release use: '
        + ', '.join(sources)
    )
    for folder, name, source in [
        ('tests/helpers', 'probe.js', 'Examples.openPublished(test, session, id);'),
        ('app/tests', 'probe.hpp', 'open_published(session, id);'),
        ('tests/cases', 'probe.qml', f'const path = "{CLI_DIR.as_posix()}/project";'),
    ]:
        witness = tmp_path / folder / name
        witness.parent.mkdir(parents=True, exist_ok=True)
        witness.write_text(source, encoding='utf-8')
    assert set(_unmarked_native_sources(tmp_path)) == {
        'tests/helpers/probe.js',
        'app/tests/probe.hpp',
        'tests/cases/probe.qml',
    }, 'The source guard reaches JS helpers, native headers and QML callers'
    live = ROOT.joinpath(*CLI_DIR.parts)
    with pytest.raises(LiveExampleAccessError, match='live example open'):
        (live / 'projects.yml').read_bytes()
    with pytest.raises(LiveExampleAccessError, match=r'live example os\.listdir'):
        os.listdir(live)  # noqa: PTH208 - exercise the requested audit event directly
    with pytest.raises(LiveExampleAccessError, match=r'live example shutil\.copytree'):
        shutil.copytree(live / CASE, tmp_path / 'copy')
    with pytest.raises(LiveExampleAccessError, match=r'live example edi\.tests\.Project\.load'):
        edi.Project.load(live / CASE / 'project')
    projects = fixture_manifest()['projects']
    for case, entry in projects.items():
        directory = fixture_project(case).parent
        actual = {
            file.relative_to(directory).as_posix(): hashlib.sha256(file.read_bytes()).hexdigest()
            for file in directory.rglob('*')
            if file.is_file()
        }
        assert actual == entry['sha256'], f'The fixed fixture retains every declared byte: {case}'


@pytest.mark.parametrize('reader', [fingerprint, source_hashes])
def test_a_source_fingerprint_passes_in_an_unmarked_test(reader):
    live = {'fingerprint': CLI_DIR, 'source_hashes': APP_DIR}[reader.__name__]
    names = [name for name in reader(ROOT) if name.startswith(live.as_posix() + '/')]
    assert names, f'The source fingerprint covers the shipped examples in {live.as_posix()}'


def test_an_example_read_beside_a_fingerprint_is_refused(tmp_path):
    name = next(name for name in fingerprint(ROOT) if name.startswith(CLI_DIR.as_posix() + '/'))
    with pytest.raises(LiveExampleAccessError, match='live example open'):
        (ROOT / name).read_bytes()
    with pytest.raises(LiveExampleAccessError, match=r'live example os\.scandir'):
        list((ROOT / CLI_DIR).glob('*/project/**/*'))
    with pytest.raises(LiveExampleAccessError, match=r'live example shutil\.copyfile'):
        shutil.copyfile(ROOT / name, tmp_path / 'copy')


@pytest.mark.live_examples('The custody control mutates a scratch copy of the real release input.')
def test_live_edit_does_not_change_the_fixed_input(tmp_path, monkeypatch):
    for source in (
        ROOT / 'app/examples/metadata.json',
        ROOT / 'tests/fixtures/projects/manifest.json',
        ROOT / 'docs/user/cli/projects.yml',
    ):
        target = tmp_path / source.relative_to(ROOT)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    live = live_case(CASE)
    fixed = fixture_project(CASE)
    shutil.copytree(live, tmp_path / live.relative_to(ROOT))
    shutil.copytree(fixed.parent, tmp_path / fixed.parent.relative_to(ROOT))
    payload = (fixed / 'project.edi').read_bytes()

    edited = live_case(CASE, tmp_path) / 'project/project.edi'
    original = b'_metadata.name pd-neut-cwl_lbco-hrpt'
    replacement = b'_metadata.name changed-live-example'
    assert original in payload, 'The fixture has the authored project name'
    edited.write_bytes(payload.replace(original, replacement, 1))
    assert replacement in edited.read_bytes(), 'The release path reads the changed app input'
    fixed = fixture_project(CASE, tmp_path) / 'project.edi'
    assert fixed.read_bytes() == payload, 'A release edit leaves the fixed regression input intact'
    (tmp_path / 'docs/user/cli/projects.yml').unlink()
    seen = []
    monkeypatch.setattr(
        cli_projects, 'run_project', lambda _root, case, *, fixed: seen.append((case, fixed)) or []
    )
    arguments = ['--root', str(tmp_path), '--project', CASE]
    assert cli_projects.main([*arguments, '--fixed']) == 0 and seen == [(CASE, True)], (
        'The development CLI selects its case even after the live registry is removed'
    )
    assert cli_projects.main(arguments) == 1, 'The release CLI requires its own live registry'
    fixed.unlink()
    with pytest.raises(ValueError, match='Incomplete fixed example project'):
        fixture_project(CASE, tmp_path)


def test_cli_archive_and_unregistered_case_are_distinct():
    archive = fixture_project('pd-neut-cwl_lbco-hrpt_h5')
    assert archive.name == 'project.h5', 'The CLI-only NeXus case keeps its original archive'
    with pytest.raises(ValueError, match='Unknown fixed example or CLI fixture'):
        fixture_project('unknown-case')


def in_saved_units(name, spec):
    """A fixed value in the units of a project saved now (ADR-0129: strain coefficients)."""
    if 'strain_coefficient' not in name:
        return spec
    return {
        **spec,
        **{
            key: pytest.approx(4e-12 * spec[key], rel=1e-9, abs=0)
            for key in ('value', 'tol_abs')
            if spec[key] is not None
        },
    }


# The present model of these has another number of free parameters, and nothing else of the
# former one is kept: a fit of that model only to count its parameters is not worth its time.
COUNTS_OF_FORMER_MODELS = {
    ('pd-neut-cwl_ceb6-d20', ''),
    ('pd-neut-cwl_cosio-d20_scan-213f', ''),
    ('pd-neut-cwl_lmo-echidna', ''),
    ('pd-neut-cwl_lmo-echidna', 'asymmetry-off'),
    ('pd-neut-cwl_y2o3-spodi', ''),
    ('pd-neut-tof_ceo2-pearl', ''),
    ('pd-neut-tof_y2cugamn4o12-wish_scan-32p', ''),
    ('pd-neut-xray-cwl_pbso4-d1a-lab', 'wavelength-held'),
    ('pd-xray-cwl_ceo2-round-robin', ''),
}


@pytest.mark.live_examples('Every shipped record keeps the values of other programs.')
def test_shipped_records_keep_every_value_of_another_program():
    shipped_cases = {path.parent.name for path in (ROOT / CLI_DIR).glob('*/expected.json')}
    fixed_cases = {path.parent.name for path in (ROOT / FIXTURES).glob('*/expected.json')}
    assert shipped_cases and shipped_cases == fixed_cases, (
        'Every shipped record has a fixed copy, and every fixed copy its shipped record: '
        f'{sorted(shipped_cases ^ fixed_cases)}'
    )
    missing = []
    for case in sorted(fixed_cases):
        fixed = json.loads((ROOT / FIXTURES / case / 'expected.json').read_text())
        shipped = json.loads((ROOT / CLI_DIR / case / 'expected.json').read_text())
        former = shipped.get('references', {})
        for variant in ('', *fixed.get('variants', {})):
            old, now, kept = (
                (record.get('variants', {}).get(variant, {}) if variant else record).get(
                    'quantities', {}
                )
                for record in (fixed, shipped, former)
            )
            missing += [
                f'{case} {variant} {name}'
                for name, spec in old.items()
                if spec['kind'] == 'reference'
                and not (name == 'n_free' and (case, variant) in COUNTS_OF_FORMER_MODELS)
                and now.get(name) != in_saved_units(name, spec) != kept.get(name)
            ]
    assert not missing, 'A value of another program is never replaced by an edi pin:\n' + (
        '\n'.join(missing)
    )


def former_model(tmp_path, change=lambda _block: None):
    """A scratch tree whose shipped example names its former model."""
    fixed = fixture_case(CASE)
    record = json.loads((fixed / 'expected.json').read_text())
    references = {
        name: spec
        for name, spec in record['quantities'].items()
        if spec['kind'] == 'reference' and name != 'n_free'
    }
    assert references, 'The fixed copy holds values of another program'
    record['references'] = {
        'engine': 'FullProf',
        'artifact': 'reference.json',
        'project': fixed.relative_to(ROOT).as_posix(),
        'difference': 'Another profile.',
        'quantities': references,
    }
    change(record['references'])
    shutil.copytree(fixed, tmp_path / fixed.relative_to(ROOT))
    manifest = Path('tests/fixtures/projects/manifest.json')
    shutil.copy2(ROOT / manifest, tmp_path / manifest)
    shipped = tmp_path / 'docs/user/cli' / CASE
    shipped.mkdir(parents=True)
    (shipped / 'expected.json').write_text(json.dumps(record))
    return shipped, tmp_path / fixed.relative_to(ROOT), references


def test_former_model_values_are_compared_with_a_fit_of_its_fixed_copy(tmp_path, monkeypatch):
    shipped, fixed, references = former_model(tmp_path)
    runs = []

    def units(source, _case, expected):
        runs.append((source, expected.get('quantities')))
        return ['rwp: too far'] if source == fixed else []

    monkeypatch.setattr(cli_projects, '_run_units', units)
    deviations = cli_projects.run_project(tmp_path, CASE)
    assert [source for source, _ in runs] == [shipped, fixed] and runs[1][1] == references, (
        'The shipped project meets its own record and the fixed copy the former values'
    )
    assert deviations == ['references: rwp: too far'], (
        'A former value the fixed copy misses fails the example'
    )


@pytest.mark.parametrize(
    'change',
    [
        lambda block: block.pop('difference'),
        lambda block: block.update(project='docs/user/cli/' + CASE),
        lambda block: next(iter(block['quantities'].values())).update(value=1.0),
        lambda block: next(iter(block['quantities'].values())).update(tol_abs=9.0, tol_rel=9.0),
        lambda block: next(iter(block['quantities'].values())).update(kind='regression-pin'),
    ],
    ids=['no-reason', 'other-project', 'value', 'limit', 'kind'],
)
def test_former_model_record_refuses_a_changed_reference(tmp_path, monkeypatch, change):
    former_model(tmp_path, change)
    monkeypatch.setattr(cli_projects, '_run_units', lambda *_: [])
    with pytest.raises(ValueError, match='references:'):
        cli_projects.run_project(tmp_path, CASE)
