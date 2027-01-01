"""Experiment descriptions migrate without changing any scientific input bytes."""

import hashlib
import importlib
import json
import re
import shutil
import warnings
from operator import itemgetter
from pathlib import Path

import gemmi
import pytest
import yaml

from tests.fixtures import cif_import_cases as case
from tests.fixtures import experiment_blocks, wish_banks
from tests.fixtures.cif_import_baseline.generate_metadata import scalars
from tests.fixtures.cif_import_baseline.generate_readers import source_path
from tests.fixtures.example_catalogue.current_selection import (
    PBSO4_LAB,
    SUCROSE_PAWLEY,
    current_app_ids,
)
from tests.fixtures.example_catalogue.fit_methods import example_methods
from tests.fixtures.metadata_transition.source_bytes import previous_bytes
from tools.testing.project_fixtures import fixed_source_path

BASE = Path(__file__).resolve().parents[2] / 'fixtures/cif_import_baseline'
PINS = json.loads((BASE / 'metadata-before.json').read_text())
FIELDS = re.compile(
    r'^_(?:experiment_type\.(?:dimensionality|polarisation)|'
    r'instrument\.(?:name|facility))\b[^\n]*\n?',
    re.MULTILINE,
)
RETIRED = re.compile(
    r'^_metadata\.(dimensionality|polarisation|instrument|facility|purpose)\b', re.MULTILINE
)


def fixed_source(name):
    return case.ROOT / fixed_source_path(source_path(name).relative_to(case.ROOT))


@pytest.mark.parametrize('row', PINS['records'], ids=itemgetter('path'))
def test_each_tracked_record_migrates_all_experiments_and_preserves_scientific_bytes(
    tmp_path, row
):
    record = fixed_source(row['path'])
    assert not RETIRED.search(record.read_text()), (
        'Every tracked project record drops the retired project-level description tags'
    )
    for experiment in row['experiments']:
        path = source_path(experiment['path'])
        data = wish_banks.read_source(fixed_source(experiment['path']))
        assert (
            hashlib.sha256(
                FIELDS.sub(
                    '',
                    previous_bytes(path.relative_to(case.ROOT).as_posix(), data).decode(),
                ).encode()
            ).hexdigest()
            == experiment['scientific_sha256']
        ), 'The textual migration preserves every scientific and fit-setting byte'
        values = case.columns(data.decode())
        for tag, expected in experiment['expected'].items():
            assert [case.native_value(v) for v in values.get(case.key(tag), [])] == [expected], (
                'Every experiment receives its own declared description: ' + tag
            )
    project = importlib.import_module(case.API).Project.load(record.parent)
    if row['path'] == (
        'tests/fixtures/background_estimate/projects/lifecycle-saved-auto/project.edi'
    ):
        # This negative estimate fixture also refuses on the recorded main API.
        with pytest.raises(
            importlib.import_module(case.API).IoError,
            match='background points or terms differ',
        ):
            project.save_as(tmp_path / 'saved')
        return
    project.save_as(tmp_path / 'saved')
    saved = tmp_path / 'saved'
    packed = experiment_blocks.packed_experiment(record.parent)
    if packed is not None:
        experiment_file = saved / packed.relative_to(record.parent)
        assert sorted(experiment_file.parent.glob('*.edi')) == [experiment_file], (
            'The grouped example descriptions save in one experiment file'
        )
        document = gemmi.cif.read_file(str(experiment_file))
        source_banks = tuple(block.name for block in gemmi.cif.read_file(str(packed)))
        described_banks = sorted(
            Path(experiment['path']).stem for experiment in row['experiments']
        )
        assert sorted(source_banks) == described_banks, (
            'The historical descriptions cover every bank of the current packed source'
        )
        assert tuple(block.name for block in document) == source_banks, (
            'The saved grouped experiment retains every original bank in source order'
        )
        for block in document:
            assert [
                gemmi.cif.as_string(value) for value in block.find_values('_edi.dataset_id')
            ] == [packed.stem], (
                'Saving experiment descriptions preserves the dataset declaration in each bank'
            )
    for experiment in row['experiments']:
        name = Path(experiment['path'])
        values = (
            case.columns(document[name.stem].as_string())
            if packed is not None
            else case.columns((saved / 'experiments' / name.name).read_text())
        )
        for tag, expected in experiment['expected'].items():
            assert [case.native_value(v) for v in values.get(case.key(tag), [])] == [expected], (
                'Loading and saving must retain every migrated description '
                'including explicit unknowns'
            )
    assert not RETIRED.search((tmp_path / 'saved/project.edi').read_text()), (
        'The writer never recreates retired project metadata'
    )


@pytest.mark.parametrize(
    ('kind', 'value'), [('dimensionality', '2D'), ('polarisation', 'polarised')]
)
def test_legacy_selectors_refuse_unadmitted_values_atomically(tmp_path, kind, value):
    api = importlib.import_module(case.API)
    source = case.project_input('structure', case.STRUCTURE, tmp_path)
    record = source / 'project.edi'
    record.write_text(record.read_text() + '\n_metadata.' + kind + ' ' + value + '\n')
    with pytest.raises(
        (ValueError, RuntimeError), match=r'(?i)' + kind + '.*' + value + '|' + value + '.*' + kind
    ):
        api.Project.load(source)


@pytest.mark.parametrize(('probe', 'polarisation'), [('neutron', '.'), ('xray', 'unpolarised')])
def test_experiment_polarisation_is_validated_against_its_probe(probe, polarisation):
    text = (
        case.ROOT / 'tests/fixtures/loop_parameter_ids/line-segment/experiments/bank.edi'
    ).read_text()
    text = text.replace('radiation_probe neutron', 'radiation_probe ' + probe)
    text += (
        '_experiment_type.dimensionality 1d\n_experiment_type.polarisation ' + polarisation + '\n'
    )
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)polarisation'):
        importlib.import_module(case.API).ExperimentFactory.from_cif_str(text)


@pytest.mark.live_examples('The shipped records and catalogue keep their converted descriptions.')
@pytest.mark.parametrize('selection', ['lbco', 'mixed', 'purpose-only'])
def test_legacy_records_convert_once_and_save_only_experiment_fields(tmp_path, capfd, selection):
    matches = [
        r
        for r in PINS['records']
        if (
            'lbco-hrpt_start-2' in r['path']
            if selection == 'lbco' and case.API == 'edi'
            else 'lab6-echidna-fcj' in r['path']
            if selection == 'lbco'
            else 'pd-neut-xray-cwl_pbso4-d1a-lab' in r['path']
            if selection == 'mixed'
            else 'fitted-auto-chebyshev' in r['path']
        )
    ]
    if not matches:
        pytest.skip('This repository carries no project of the selected legacy shape')
    row = matches[0]
    source = tmp_path / 'legacy'
    shutil.copytree((case.ROOT / row['path']).parent, source)
    (source / 'project.edi').write_text(row['legacy_record'])
    for path in (source / 'experiments').glob('*.edi'):
        path.write_text(FIELDS.sub('', path.read_text()))
    capfd.readouterr()
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        project = importlib.import_module(case.API).Project.load(source)
    notes = [str(w.message) for w in caught] + capfd.readouterr().err.splitlines()
    for name in RETIRED.findall(row['legacy_record']):
        assert sum('_metadata.' + name in n for n in notes) == 1, (
            'Each retired tag emits one load warning naming that tag'
        )
    project.save_as(tmp_path / 'saved')
    assert not RETIRED.search((tmp_path / 'saved/project.edi').read_text()), (
        'A legacy record is converted on read and saved without its retired tags'
    )
    for experiment in row['experiments']:
        values = case.columns(
            (tmp_path / 'saved/experiments' / Path(experiment['path']).name).read_text()
        )
        for tag, expected in experiment['expected'].items():
            if selection == 'mixed' and tag in {'_instrument.name', '_instrument.facility'}:
                wanted = '?'
            else:
                wanted = expected
            assert [case.native_value(v) for v in values.get(case.key(tag), [])] == [wanted], (
                'Legacy descriptions are assigned per experiment and mixed '
                'probes do not inherit one instrument'
            )
    with warnings.catch_warnings(record=True) as reopened:
        warnings.simplefilter('always')
        importlib.import_module(case.API).Project.load(tmp_path / 'saved')
    assert not any('_metadata.' in str(w.message) for w in reopened), (
        'A reopened migrated project has no retired-tag warning'
    )


def test_migration_ledger_covers_exactly_the_frozen_pre_move_population():
    manifest = case.ROOT / 'tests/fixtures/metadata_migration.tsv'
    assert manifest.is_file(), (
        'The visible migration ledger records every original project and experiment'
    )
    text = manifest.read_text()
    for row in PINS['records']:
        for experiment in row['experiments']:
            assert experiment['path'] in text or (
                Path(experiment['path']).name in text and str(Path(row['path']).parent) in text
            ), 'Every pre-move experiment appears in the migration ledger'


@pytest.mark.live_examples('The shipped records and catalogue keep their converted descriptions.')
def test_example_facets_follow_the_pre_move_catalogue_and_each_experiment():
    if case.API != 'edi':
        pytest.skip('The application catalogue belongs to the product repository')
    current = json.loads((case.ROOT / 'app/examples/metadata.json').read_text())['examples']
    methods = example_methods()
    assert list(current) == current_app_ids(), (
        'The live catalogue follows the current owner selection and its declared order'
    )
    assert {name: entry['values']['calculation'] for name, entry in current.items()} == (
        methods
    ), 'Each listed example declares the calculation facets of its saved project structures'

    def facet_value(key, value):
        if key == 'polarisation' and value == '__not_applicable__':
            return '.'
        if (
            key in {'instruments', 'facilities'} and value == ''  # noqa: PLC1901 - null and false are not string placeholders
        ):
            return '?'
        return value

    def normalize(values):
        return {
            key: sorted(facet_value(key, token) for token in tokens)
            for key, tokens in values.items()
        }

    for name, entry in PINS['catalogue']['examples'].items():
        current_name = source_path(name + '/').name
        if current_name == PBSO4_LAB:
            assert current_name not in current, 'PbSO4 is listed as its joint fit only'
            continue
        magnetic_scan = current_name == 'pd-neut-cwl_cosio-d20_scan'
        if magnetic_scan:
            assert current_name not in current, (
                'The magnetic 213-file scan replaces the old nuclear scan in the app catalogue'
            )
            current_name = 'pd-neut-cwl_cosio-d20_scan-213f'
        actual = current[current_name]['values']
        expected = dict(entry['values'])
        expected['structure'] = ['crystal', 'magnetic'] if magnetic_scan else ['crystal']
        expected['dimensionality'] = ['1d']
        expected['polarisation'] = ['unpolarised'] if expected['probe'] == ['neutron'] else ['.']
        expected['calculation'] = methods[current_name]
        if name == 'pd-neut-xray-cwl_pbso4-d1a-lab':
            expected['instruments'] = ['?', 'D1A']
            expected['facilities'] = ['?', 'ILL']
            expected['polarisation'] = ['.', 'unpolarised']

        assert normalize(actual) == normalize(expected), (
            'Every bundled example preserves its facets through the '
            'declared experiment-level conversion: ' + current_name
        )

    source = case.ROOT / 'docs/user/cli' / SUCROSE_PAWLEY / 'project/experiments/bm11.edi'
    experiment = gemmi.cif.read_file(str(source)).sole_block()
    tags = {
        'sampleForm': '_experiment_type.sample_form',
        'beamMode': '_experiment_type.beam_mode',
        'probe': '_experiment_type.radiation_probe',
        'scatteringType': '_experiment_type.scattering_type',
        'dimensionality': '_experiment_type.dimensionality',
        'polarisation': '_experiment_type.polarisation',
        'instruments': '_instrument.name',
        'facilities': '_instrument.facility',
    }
    wanted = {
        key: [gemmi.cif.as_string(experiment.find_value(tag)) or '.'] for key, tag in tags.items()
    }
    listed = current[SUCROSE_PAWLEY]['values']
    assert normalize({key: listed[key] for key in tags}) == wanted, (
        'The sucrose entry takes its experiment facets from the authored 11-BM data block'
    )


@pytest.mark.parametrize('probe', ['neutron', 'xray'])
def test_description_members_expose_the_effective_probe_defaults(probe):
    text = (
        case.ROOT / 'tests/fixtures/loop_parameter_ids/line-segment/experiments/bank.edi'
    ).read_text()
    text = text.replace('radiation_probe neutron', 'radiation_probe ' + probe)
    text += '\n_instrument.name ReferenceInstrument\n_instrument.facility ReferenceFacility\n'
    obj = importlib.import_module(case.API).ExperimentFactory.from_cif_str(text)
    assert obj.experiment_type.dimensionality == '1d', (
        'Omitted dimensionality exposes its effective one-dimensional value'
    )
    assert obj.experiment_type.polarisation == ('unpolarised' if probe == 'neutron' else '.'), (
        'Omitted polarisation exposes the effective value of this radiation probe'
    )
    assert obj.instrument.name == 'ReferenceInstrument', (
        'A declared instrument is exposed through the public description member'
    )
    assert obj.instrument.facility == 'ReferenceFacility', (
        'A declared facility is exposed through the public description member'
    )


@pytest.mark.live_examples('The shipped records and catalogue keep their converted descriptions.')
def test_registry_keeps_verification_as_a_declared_catalogue_flag():
    expected = {
        Path(row['path']).parts[3]
        for row in PINS['records']
        if row['path'].startswith('docs/user/cli/')
        and scalars(row['legacy_record']).get('_metadata.purpose') == 'verification'
    }
    registry = yaml.safe_load((case.ROOT / 'docs/user/cli/projects.yml').read_text())
    actual = {row['id'] for row in registry['projects'] if row.get('verification') is True}
    assert expected, 'The frozen CLI records include real verification projects'
    assert actual == expected, (
        'Every retired verification purpose becomes an explicit boolean catalogue flag'
    )
    bundled = json.loads((case.ROOT / 'app/examples/metadata.json').read_text())['examples']
    assert not actual.intersection(bundled), (
        'The app catalogue excludes projects marked for verification'
    )
