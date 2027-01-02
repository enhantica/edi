"""Exercise each retained scan, recipe, loop and numeric-input witness through its caller."""

import itertools
import json
import shutil
from pathlib import Path

import pytest

from tests.fixtures.multiphase import support
from tests.fixtures.table_display import metadata_bytes
from tests.integration.py import test_c11_t62_vendored_scan as scan
from tests.integration.py import test_e04_t2_build_contract as loops
from tests.system.py import test_e04_t11_wasm_delivery as native
from tools.testing.project_fixtures import fixed_source_path

pytestmark = pytest.mark.live_examples(
    'The release custody checker is exercised against modified publication trees.'
)

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('channel', ['scan', 'agreement', 'loops', 'native'])
@pytest.mark.parametrize('damage', ['descriptor', 'science', 'data', 'inventory'])
def test_catalogue_projection_refuses_every_retained_input_escape(
    tmp_path, monkeypatch, channel, damage
):
    case = {
        'scan': 'pd-neut-cwl_cosio-d20_scan-324f',
        'agreement': 'pd-neut-cwl_yap-spodi_3k',
        'loops': 'pd-neut-cwl_lab6-echidna_fcj-asymmetry',
        'native': 'pd-neut-cwl_lbco-hrpt_start-4',
    }[channel]
    relative = Path('docs/user/cli') / case / 'project'
    # The native check reads the fixed copies of the examples, the others the published folders.
    project = tmp_path / (fixed_source_path(relative) if channel == 'native' else relative)
    shutil.copytree(ROOT / fixed_source_path(relative), project)
    if channel == 'native':
        catalogue = json.loads((native.FIXTURE / 'catalogue-native.json').read_text())
        for record in catalogue.values():
            fixed = fixed_source_path(record['project'])
            shutil.copytree(ROOT / fixed, tmp_path / fixed)
    monkeypatch.setattr(metadata_bytes, 'ROOT', tmp_path)
    module = {'scan': scan, 'loops': loops, 'native': native}.get(channel)
    if module is not None:
        monkeypatch.setattr(module, 'ROOT', tmp_path)
    fixture_paths = {
        'scan': [
            'tests/fixtures/c11_t62/scan-inputs.json',
            'tests/fixtures/constraint_expressions/byte-pins.json',
            'tests/fixtures/e04_t12_public_release/saved-metadata.json',
            'tests/fixtures/e04_t12_public_release/project-metadata.json',
        ],
        'loops': [
            'tests/fixtures/e04_t2/loops.json',
            'tests/fixtures/e04_t2/generate.py',
            'tests/fixtures/e04_t2/replacement-input.json',
            'tests/fixtures/e04_t2/reflections.json',
        ],
    }.get(channel, [])
    for name in fixture_paths:
        target = tmp_path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / name, target)
    experiment = next((project / 'experiments').glob('*.edi'))
    counter = itertools.count()

    def observe():
        if channel == 'scan':
            scan.test_cli_scan_contains_the_original_inputs()
            scan.test_cli_full_scan_has_every_reversed_temperature_pair()
        elif channel == 'agreement':
            support.stage_delivered_corpus_project(
                project, 'yap-spodi-3k', tmp_path / ('staged-' + str(next(counter)))
            )
        elif channel == 'loops':
            loops.test_loop_expectations_cover_fixture_bytes(
                experiment.relative_to(tmp_path).as_posix()
            )
        else:
            native.test_native_fixture_is_bound_to_the_committed_nontrivial_project()

    observe()
    native_corpus_transport_control(tmp_path, monkeypatch, observe, channel)
    if damage == 'descriptor':
        target = project / 'project.edi' if channel in {'scan', 'native'} else experiment
        tag = '_metadata.title' if target.name == 'project.edi' else '_experiment_type.sample_form'
        with target.open('a') as stream:
            stream.write('\n' + tag + ' "wrong or duplicate"\n')
    elif damage == 'science':
        with experiment.open('a') as stream:
            stream.write('\n_peak_profile.cutoff_widths 3.125\n')
    elif damage == 'data':
        target = next(project.rglob('*.dat'), experiment)
        with target.open('a') as stream:
            stream.write('\n12.5 31.76 0.75\n')
    elif channel == 'loops':
        with experiment.open('a') as stream:
            stream.write('\nloop_\n_unexpected.id\nextra\n')
    else:
        directory = {
            'scan': project / 'experiments/d20_scan',
            'agreement': project / 'structures',
            'native': project,
        }[channel]
        (directory / ('extra.dat' if channel == 'scan' else 'extra.edi')).write_text(
            'extra\n', newline='\n'
        )
    with pytest.raises((AssertionError, ValueError) if channel == 'native' else AssertionError):
        observe()


def native_corpus_transport_control(tmp_path, monkeypatch, observe, channel):
    if channel != 'agreement':
        return
    source_case = support.corpus_case_dir('yap-spodi-3k')
    transported = tmp_path / 'native-corpus'
    shutil.copytree(source_case, transported)
    for path in (transported / 'project').rglob('*.edi'):
        path.write_bytes(path.read_bytes().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n'))
    with monkeypatch.context() as patch:
        patch.setattr(support, 'corpus_case_dir', lambda _case: transported)
        observe()
        changed = next((transported / 'project').rglob('*.dat'), None)
        if changed is None:
            changed = next((transported / 'project/experiments').glob('*.edi'))
        changed.write_bytes(changed.read_bytes() + b'\n# unexpected source byte\n')
        with pytest.raises(AssertionError, match='delivered data and recipe'):
            observe()
