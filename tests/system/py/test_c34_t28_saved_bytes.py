"""gate 5: retain the immutable pre-move byte pins.

Before : raw corpus inputs and saved bytes equalled the old hashes.
After inherited main cf5d5253: reverse only the six declared seed changes,
check/remove exactly one canonical calculator block per saved experiment,
and compare every other byte and the full file inventory to the same pins.
The later manual estimate category has a separately labelled exact byte extension.
"""

import hashlib
import importlib.util
import json
import math
import re
import shutil
import zipfile
from pathlib import Path

import gemmi
import pytest

from tests.fixtures import experiment_blocks
from tests.fixtures.background_estimate import manual_bytes as estimate_bytes
from tests.fixtures.excluded_display.historical_bytes import (
    current_excluded_bytes,
    historical_excluded_bytes,
    retained_hashes,
)
from tests.fixtures.fitting_modes.historical_bytes import historical_analysis
from tests.fixtures.loop_parameter_ids.historical_bytes import historical_fit_membership
from tests.fixtures.loop_parameter_ids.historical_fit_ids import historical_fit_ids
from tests.fixtures.metadata_transition import (
    example_starts,
    latp_scan,
    retired_source_fields,
    schema_six_inputs,
)
from tests.fixtures.metadata_transition.task_inputs import saved_analysis
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes
from tests.fixtures.project_save.carried_results import CASES as CARRIED_CASES
from tests.fixtures.project_save.carried_results import carried_hashes
from tests.fixtures.project_save.computed_columns import check as check_computed
from tests.fixtures.report_units.iucr_reference import saved_record, without_default_rule
from tests.fixtures.report_units.saved_iucr import rounded_pins
from tests.fixtures.table_display import metadata_bytes, stored_id_bytes
from tests.fixtures.weight_fractions.single_phase_bytes import historical_single_fraction

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/c34_t28_baseline'
BASELINE = json.loads((FIXTURE / 'saved-bytes.json').read_text())
SPEC = importlib.util.spec_from_file_location('c34_bytes', FIXTURE / 'generate_bytes.py')
REFERENCE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(REFERENCE)
EXTENSION = json.loads(
    (ROOT / 'tests/fixtures/c15_t2_polarization/regression-pins.json').read_text()
)

RELATIONS = json.loads((ROOT / 'tests/fixtures/constraint_expressions/byte-pins.json').read_text())
INPUT_TRANSITIONS = json.loads(
    (ROOT / 'tests/fixtures/project_save/input-transitions.json').read_text()
)
REVIEWED_INPUT_EDITS = INPUT_TRANSITIONS['reviewed_edits']
ADMITTED_CASES = INPUT_TRANSITIONS['introduced']
ASSEMBLY_SEEDS = INPUT_TRANSITIONS['assembly_seeds']
NCAF_RELATION_CASES = {case for case in RELATIONS['cases'] if 'ncaf-wish' in case}
SI_TIED_CASES = {
    'corpus:si-sepd-s2/project',
    'corpus:si-sepd-s5/project',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_start-2/project',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_start-5/project',
}
TOF_POSITION_CASES = SI_TIED_CASES | {
    'corpus:ncaf-wish-2bank-s3/project',
    'corpus:ncaf-wish-3bank-s5/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-3bank_start-5/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-fullprof/project',
}
NEW_FIXED_POINTS = {
    **BASELINE.get('post_feature_fixed_points', {}),
    **ADMITTED_CASES,
    **{case: row['after'] for case, row in INPUT_TRANSITIONS['cases'].items()},
}
ADDED_FIXED_POINTS = {
    'corpus:lam7o3-p021/project',
    'corpus:single-crystal-joint-larson/project',
    'corpus:single-crystal-senju-taurine-converged/project',
}
SINGLE_CRYSTAL_FIXED_POINTS = {
    'repo:docs/user/cli/sc-neut-tof_taurine-unknown_basic/project',
    'corpus:single-crystal-page-cwl-tbti-isotropic-extinction/project',
    'corpus:single-crystal-page-tof-taurine-basic/project',
    'corpus:single-crystal-tof-taurine-basic/project',
    'corpus:single-crystal-page-cwl-pr2nio4-basic/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_basic/project',
    'corpus:single-crystal-cwl-tbti-anisotropic-adp/project',
    'corpus:single-crystal-page-cwl-tbti-anisotropic-adp/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_anisotropic-adp/project',
    'repo:docs/user/cli/sc-neut-cwl_pr2nio4-5c2/project',
    'repo:docs/user/cli/sc-neut-cwl_pr2nio4-5c2_basic/project',
    'corpus:single-crystal-cwl-tbti-basic/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/project',
    'corpus:single-crystal-cwl-pr2nio4-basic/project',
    'repo:docs/user/cli/sc-neut-tof_taurine-senju/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction/project',
    'corpus:single-crystal-page-cwl-tbti-basic/project',
}


def restored_source(source, tmp_path):
    restored = metadata_bytes.restore(source, tmp_path / 'descriptive-input')
    if REFERENCE.hashes(restored) != REFERENCE.hashes(source):
        old_saved, new_saved = tmp_path / 'descriptive-old', tmp_path / 'descriptive-new'
        control = metadata_bytes.description_control(
            source, restored, tmp_path / 'description-only'
        )
        REFERENCE.observe(control, old_saved)
        REFERENCE.observe(source, new_saved)
        metadata_bytes.check_saved(source, old_saved, new_saved)
    else:
        restored = source
    return current_source(restored, tmp_path)


def current_source(source, tmp_path):
    changes = {}
    for path in (source / 'experiments').glob('*.edi'):
        authored = path.read_bytes()
        if authored.startswith(b'data_') and b'\ndata_' in authored:
            changed = b'\n'.join(
                current_excluded_bytes(f'experiments/{name}.edi', bank)
                for name, bank in experiment_blocks.unpack(authored).items()
            )
        else:
            changed = current_excluded_bytes('experiments/' + path.name, authored)
        if changed != authored:
            changes[path.name] = changed
    if not changes:
        return source
    destination = tmp_path / 'current-input'
    shutil.copytree(source, destination)
    for name, contents in changes.items():
        (destination / 'experiments' / name).write_bytes(contents)
    return destination


def historical_copy(source, destination):
    shutil.copytree(source, destination)
    for path in (destination / 'experiments').glob('*.edi'):
        path.write_bytes(historical_excluded_bytes('experiments/' + path.name, path.read_bytes()))
    return destination


def historical_input_hashes(source, *, excluded=False):
    result = REFERENCE.hashes(source, excluded=excluded)
    analysis = source / 'analysis/analysis.edi'
    if analysis.is_file():
        result['analysis/analysis.edi'] = hashlib.sha256(
            historical_fit_ids(source, analysis.read_bytes())
        ).hexdigest()
    return result


def grouped_bank_copy(project, destination, authored_file):
    if authored_file is None:
        return project
    packed = project / 'experiments' / authored_file.name
    if not packed.is_file():
        return project
    assert sorted(packed.parent.rglob('*.edi')) == [packed], (
        'The grouped experiment must be the only physical experiment file'
    )
    authored = experiment_blocks.unpack(authored_file.read_bytes())
    blocks = experiment_blocks.unpack(native_edi_bytes(packed.read_bytes()))
    assert tuple(blocks) == tuple(authored), (
        'The packed experiment must preserve every authored bank identity and its order'
    )
    shutil.copytree(project, destination)
    (destination / 'experiments' / packed.name).unlink()
    for bank, block in blocks.items():
        (destination / 'experiments' / f'{bank}.edi').write_bytes(
            experiment_blocks.historical_bank_bytes(block, packed.stem)
        )
    return destination


def historical_si_cell_spelling(legacy):
    path = legacy / 'structures/si.edi'
    data = path.read_bytes()
    assert data.splitlines().count(b'_cell.length_a 5.4310(10)') == 1, (
        'The Si cell leader must retain its authored length and rounded uncertainty'
    )
    for axis in (b'b', b'c'):
        field = b'_cell.length_' + axis
        assert data.splitlines().count(field + b' 5.4310') == 1, (
            'Tied Si lengths keep the same decimal places as the leader without an uncertainty'
        )
        data = data.replace(field + b' 5.4310\n', field + b' 5.431\n', 1)
    path.write_bytes(data)


def historical_tof_positions(authored, saved):
    tag = '_data.time_of_flight'
    original = list(gemmi.cif.read_file(str(authored)).sole_block().find_values(tag))
    written = list(gemmi.cif.read_string(saved.decode()).sole_block().find_values(tag))
    assert original and written == original, (
        'ADR-0017 preserves every authored TOF position spelling in its original row'
    )
    table = re.search(
        rb'(?m)^_data\.time_of_flight\n(?:_data\.[^\n]+\n)*(?P<rows>(?:[+-]?\d[^\n]*\n)+)', saved
    )
    assert table is not None, 'The saved measured loop begins with its TOF position column'
    rows = table['rows'].splitlines(keepends=True)
    assert [row.split(maxsplit=1)[0].decode() for row in rows] == written, (
        'The legacy byte projection must reach exactly the measured TOF tokens'
    )
    projected = []
    for row in rows:
        token = row.split(maxsplit=1)[0]
        legacy = token.rstrip(b'0').rstrip(b'.') if b'.' in token else token
        projected.append(legacy + row[len(token) :])
    return saved[: table.start('rows')] + b''.join(projected) + saved[table.end('rows') :]


def observe_legacy_pin(
    source,
    destination,
    *,
    calculator=False,
    order_reference=None,
    authored_banks=None,
    case=None,
):
    destination.parent.mkdir(parents=True, exist_ok=True)
    REFERENCE.observe(source, destination, calculator=calculator and authored_banks is None)
    if authored_banks is not None and (source / 'experiments' / authored_banks.name).is_file():
        assert (destination / 'experiments' / authored_banks.name).is_file(), (
            'Saving a grouped experiment must retain its authored physical file'
        )
    source = grouped_bank_copy(source, destination.with_name('input-banks'), authored_banks)
    destination = grouped_bank_copy(
        destination, destination.with_name('saved-banks'), authored_banks
    )
    legacy = stored_id_bytes.ordinal_copy(
        source, destination, destination.with_name('ordinal-pin')
    )
    for path in (legacy / 'experiments').glob('*.edi'):
        restored = historical_single_fraction('experiments/' + path.name, path.read_bytes())
        if case in NCAF_RELATION_CASES:
            original = (source / 'experiments' / path.name).read_bytes()
            if case.startswith('corpus:'):
                original = historical_corpus_absorption(original)
            restored = retired_source_fields.saved_fixed_zero_absorption(restored, original)
        if case in TOF_POSITION_CASES:
            restored = historical_tof_positions(source / 'experiments' / path.name, restored)
        path.write_bytes(restored)
    analysis = legacy / 'analysis/analysis.edi'
    if analysis.is_file():
        analysis.write_bytes(
            historical_analysis(
                source,
                historical_fit_ids(
                    source,
                    saved_analysis(historical_fit_membership(analysis.read_bytes()), source),
                ),
            )
        )
    if case in SI_TIED_CASES:
        historical_si_cell_spelling(legacy)
    if case in {
        'corpus:cosio-d20-scan-3f/project',
        'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project',
        'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-324f/project',
    }:
        view = b'_structure_view.show_moments true'
        record = legacy / 'project.edi'
        contents = record.read_bytes()
        assert metadata_bytes.records(
            (source / 'project.edi').read_bytes(), {'_structure_view.show_moments'}
        ) == {'_structure_view.show_moments': 'true'}, (
            'ADR-0078 saves the explicit magnetic moment view declaration'
        )
        assert contents.count(view + b'\n\n') == 1, (
            'The saved project declares the authored moment view exactly once'
        )
        record.write_bytes(contents.replace(view + b'\n\n', b'', 1))
    if not calculator:
        record = legacy / 'project.edi'
        record.write_bytes(without_default_rule('project.edi', record.read_bytes()))
    return (
        REFERENCE.saved_hashes(legacy, order_reference=order_reference)
        if calculator
        else REFERENCE.hashes(legacy, order_reference=order_reference)
    )


#  projects postdate the immutable  pre-move source closure.
# Their serialization is checked by a second-save fixed point, never a rewritten old pin.
POLYNOMIAL_CASES = [
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project',
    'repo:docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/project',
    'corpus:beer-ferrite-austenite/project',
    'corpus:yap-spodi-3k/project',
    'repo:docs/user/cli/pd-neut-cwl_yap-spodi_3k/project',
    'corpus:background-cecoal/project',
    'corpus:background-lab6/project',
    'corpus:background-pearl/project',
    'corpus:lam7o3-p021/project',
    'repo:docs/user/cli/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project',
    'repo:docs/user/cli/pd-neut-tof_cecoal-polaris_chebyshev/project',
    'repo:docs/user/cli/pd-neut-tof_ceo2-pearl_polynomial/project',
]


# New relation data keeps its own fixed-point witness and never replaces an old pin.
RELATION_CASES = ['corpus:constraint-covariance/project']
FCJ_CASES = ['corpus:lab6-echidna-fcj/project']

# New CLI subjects retain all source bytes and the complete second-save fixed point;
# they do not replace or regenerate any historical serialization pin.
ADP_AND_SCAN_CASES = [
    'repo:docs/user/cli/pd-neut-cwl_y2o3_beta-adp/project',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project',
]


def test_saved_byte_inventory_covers_every_current_cli_and_corpus_project(tmp_path):
    # Before: all inputs existed before the move. After : preserve
    # every old witness, with separately labelled post-feature LiF pins.
    additions = {'corpus:lif-xray-s1/project'}
    if REFERENCE.PACKAGE == 'edi':
        additions.add('repo:docs/user/cli/pd-xray-cwl_lif_single/project')
    assert set(EXTENSION['cases']) == additions, '/ only new LiF projects use post-feature pins'
    assert additions.isdisjoint(BASELINE['cases']), (
        '/ no old byte witness is replaced by a post-feature pin'
    )
    catalogue = json.loads(
        (ROOT / 'tests/fixtures/example_catalogue/catalogue-selection.json').read_text()
    )['cases']
    current_cases = {'repo:docs/user/cli/' + row['id'] + '/project' for row in catalogue}
    assert set(NEW_FIXED_POINTS) == current_cases | {
        'repo:docs/user/cli/pd-neut-cwl_lab6-11b-echidna_basic/project',
        'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan/project',
        'repo:docs/user/cli/pd-neut-tof_diamond-dream_mcstas/project',
        'repo:docs/user/cli/pd-xray-cwl_latp_scan-4f/project',
        'repo:docs/user/cli/pd-xray-cwl_lif_single/project',
        'repo:docs/user/cli/pd-xray-cwl_pbso4-lab_round-robin/project',
    } | SINGLE_CRYSTAL_FIXED_POINTS | {
        'corpus:multiphase-scales/project'
    } | ADDED_FIXED_POINTS | set(ADMITTED_CASES), (
        'every declared extended or new X-ray input retains its separate complete byte witness'
    )
    assert set(NEW_FIXED_POINTS).isdisjoint(BASELINE['cases']), (
        'a new project invariant cannot replace any old serialization oracle'
    )
    inputs = REFERENCE.inputs()
    for case, row in ASSEMBLY_SEEDS.items():
        assert (ROOT / row['builder']).is_file(), (
            'Each pre-assembly seed has its declared data assembly route'
        )
        assert REFERENCE.hashes(inputs[case]) == row['input_sha256'], (
            'The pre-assembly seed retains its complete input bytes for the guide builder'
        )
    assert set(inputs) == (
        set(BASELINE['cases'])
        | set(ASSEMBLY_SEEDS)
        | additions
        | set(POLYNOMIAL_CASES)
        | set(ADP_AND_SCAN_CASES)
        | set(FCJ_CASES)
        | set(NEW_FIXED_POINTS)
        | (set(RELATION_CASES) & set(inputs))
    ), (
        ' I22 every project must retain its pre-move byte witness, labelled '
        ' LiF pin or explicit  serialization fixed-point witness; '
        'or a declared relation/FCJ-corpus fixed point; no unknown project may be omitted'
    )
    expected_cases = {
        'corpus:cosio-d20-scan-3f/project',
        'corpus:ncaf-wish-3bank-s5/project',
        *(
            'repo:docs/user/cli/' + name + '/project'
            for name in (
                'pd-neut-cwl_cosio-d20_scan-3f',
                'pd-neut-cwl_cosio-d20_scan-324f',
                'pd-neut-tof_ncaf-wish-3bank_start-5',
                'pd-neut-tof_ncaf-wish-5bank_start-5',
                'pd-neut-tof_ncaf-wish-5bank_start-fullprof',
            )
        ),
    }
    assert set(RELATIONS['cases']) == expected_cases, (
        'the byte extension must apply only to the seven declared model changes'
    )
    # Closed-form controls for the only inherited-byte mapping, independent of
    # the engine. Both input and output must refuse a missing, duplicate,
    # unsupported, or additional calculator declaration.
    experiment = tmp_path / 'experiments/d20.edi'
    experiment.parent.mkdir()
    ordinary = b'data_d20\n\n_peak.broad_gauss_u 0.125\n'
    canonical = b'_calculator.type crysta\n\n'
    experiment.write_bytes(ordinary + canonical)
    expected = REFERENCE.hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical.replace(b'crysta', b'cryspy'))
    legacy = REFERENCE.hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical)
    assert REFERENCE.legacy_input_hashes(tmp_path, 'corpus:cosio-d20-s1/project') == legacy, (
        ' I22 the inherited seed mapping preserves every non-calculator input byte'
    )
    for declaration in (
        b'',
        canonical * 2,
        canonical.replace(b'crysta', b'other'),
        canonical + b'_calculator.extra 0.375\n',
    ):
        experiment.write_bytes(ordinary + declaration)
        with pytest.raises(AssertionError, match=' I22'):
            REFERENCE.legacy_input_hashes(tmp_path, 'corpus:cosio-d20-s1/project')
        with pytest.raises(AssertionError, match=' I22'):
            REFERENCE.saved_hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical)
    assert REFERENCE.hashes(tmp_path) == expected, (
        ' I22 calculator controls restore their independent supported input'
    )
    experiment.write_bytes(ordinary)
    old_saved = REFERENCE.hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical)
    assert REFERENCE.saved_hashes(tmp_path) == old_saved, (
        ' I22 removing the required calculator block preserves every old output byte'
    )
    record = tmp_path / 'project.edi'
    rule = b'_su_format.rule iucr_99\n'
    record.write_bytes(canonical + rule)
    assert (
        REFERENCE.saved_hashes(tmp_path)['project.edi'] == hashlib.sha256(canonical).hexdigest()
    ), (
        'Calculator-like bytes outside experiments survive '
        'the checked two-digit default declaration'
    )
    for setting in (
        b'',
        rule * 2,
        rule.replace(b'iucr_99', b'iucr_19'),
        rule + b'_su_format.extra invalid\n',
    ):
        record.write_bytes(canonical + setting)
        with pytest.raises(AssertionError, match=r'default|s\.u\.'):
            REFERENCE.saved_hashes(tmp_path)
    record.write_bytes(canonical + rule)
    experiment.write_bytes(ordinary.replace(b'0.125', b'0.126') + canonical)
    assert (
        REFERENCE.saved_hashes(tmp_path)['experiments/d20.edi'] != old_saved['experiments/d20.edi']
    ), ' I22 a non-calculator change still refuses the retained output oracle'
    check_excluded_transition()
    axes = (
        b'_background.origin 40111.8789123\nloop_\n_background.id\n'
        b'_background.position\n_background.intensity\npoint 40111.8789 1.23456789()\n'
        b'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        b'1 66503.6875 132603.0938\n'
    )
    assert saved_record(axes) == axes.replace(b'1.23456789()', b'1.23457()'), (
        'Independent saved-token projection rounds model parameters while retaining '
        'exact anchor abscissae, exclusion boundaries and basis settings'
    )


def check_excluded_transition():
    d = 1.54 / (2 * math.sin(math.radians(15)))
    header = (
        b'_instrument.setup_wavelength 1.54\nloop_\n_data.two_theta\n'
        b'_data.d_spacing\n_data.intensity_meas\n_data.intensity_calc\n'
        b'_data.intensity_bkg\n_data.calc_status\n'
    )
    row = f'30 {d:.17g} 123 . . excl\n'.encode()
    included = b'31 2.9 124 125 126 incl\n'
    modern = header + row + included
    legacy = header + b'30 0. 123 0. 0. excl\n' + included
    assert historical_excluded_bytes('experiments/d20.edi', modern) == legacy, (
        'ADR-0096 historical comparison changes only the three authorized excluded tokens'
    )
    assert (
        historical_excluded_bytes(
            'experiments/d20.edi', current_excluded_bytes('experiments/d20.edi', legacy)
        )
        == legacy
    ), 'The copy-only current-input conversion retains the complete original byte pin'
    with pytest.raises(ValueError, match='Only old excluded zeros'):
        current_excluded_bytes(
            'experiments/d20.edi', legacy.replace(b'0. 0. excl', b'7.75 0. excl')
        )
    for damaged in (
        row.replace(f'{d:.17g}'.encode(), b'9.75'),
        row.replace(b'. . excl', b'0. . excl'),
    ):
        with pytest.raises(ValueError, match=r'conversion|dots'):
            historical_excluded_bytes('experiments/d20.edi', header + damaged + included)
    for damaged in (
        modern.replace(b'123', b'124'),
        modern.replace(b'125', b'127'),
        modern + b'# changed companion byte\n',
    ):
        assert historical_excluded_bytes('experiments/d20.edi', damaged) != legacy, (
            'The excluded-cell transition cannot mask measured, included or unrelated byte changes'
        )


def assert_saved_projection(source, tmp_path, previous, case, record_property):
    order_reference = carried_hashes(previous, case)
    ordinary = observe_legacy_pin(
        source,
        tmp_path / 'saved',
        calculator=True,
        order_reference=order_reference,
        authored_banks=experiment_blocks.packed_experiment(ROOT / case.removeprefix('repo:')),
        case=case,
    )
    # Both historical views concern the same written bytes. A second identical
    # load/save supplies no extra witness; project those bytes through each policy.
    converted = REFERENCE.saved_hashes(
        tmp_path / 'ordinal-pin', excluded=True, order_reference=order_reference
    )
    actual = retained_hashes(ordinary, converted, previous)
    if case in CARRIED_CASES:
        record_property(
            'carried_computed_columns',
            json.dumps(check_computed(tmp_path / 'saved', __import__('edi')), sort_keys=True),
        )
        record_property(
            'carried_result_hashes',
            json.dumps(
                {
                    'case': case,
                    'before': previous,
                    'after': actual,
                },
                sort_keys=True,
            ),
        )
    assert actual == carried_hashes(previous, case), (
        ' I22 save must retain the pre-move bytes of every file in this project'
    )


def historical_corpus_absorption(data):
    anchor = b'_absorption.abscor1 0.0(10)\n'
    removed = b'_absorption.abscor2 0.0\n'
    assert data.count(anchor) == 1 and removed not in data, (
        'ADR-0123 retires only the zero-valued second absorption coefficient'
    )
    return data.replace(anchor, anchor + removed, 1)


def legacy_corpus_absorption_hashes(source, expected):
    """Recover the three old NCAF source files through Crysta ADR-0123 only."""
    hashes = {}
    for name in ('wish_2_9.edi', 'wish_4_7.edi', 'wish_5_6.edi'):
        relative = f'experiments/{name}'
        data = historical_corpus_absorption((source / relative).read_bytes())
        digest = hashlib.sha256(data).hexdigest()
        assert digest == expected[relative], (
            'Restoring the retired zero must recover every byte of the pinned NCAF source'
        )
        hashes[relative] = digest
    return hashes


def assert_relation_input_hashes(source, tmp_path, case, expected):
    source = grouped_bank_copy(
        source,
        tmp_path / 'relation-input-banks',
        experiment_blocks.packed_experiment(ROOT / case.removeprefix('repo:')),
    )
    current = historical_input_hashes(source)
    excluded = historical_input_hashes(source, excluded=True)
    if case == 'corpus:ncaf-wish-3bank-s5/project':
        authorized = legacy_corpus_absorption_hashes(source, expected)
        current.update(authorized)
        excluded.update(authorized)
    assert retained_hashes(current, excluded, expected) == expected, (
        'The current model must match the explicitly labelled post-change regression pin'
    )


def assert_pbso4_replacement(source, tmp_path):
    first, second = tmp_path / 'first', tmp_path / 'second'
    once = REFERENCE.observe(source, first)
    assert REFERENCE.observe(first, second) == once, (
        'The replacement Npr5 PbSO4 model must reach a byte-exact save fixed point'
    )
    edi = __import__('edi')
    profile = edi.Project.load(first).experiments[0].peak_profile
    assert (
        profile.function == edi.PeakProfileTypeEnum.CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI
        and profile.mixing_eta_0.value == 0.25
        and profile.mixing_eta_0.free
    ), 'The replacement Npr5 selector retains the authored free mixing value on its profile'


def reviewed_input_hashes(source, case):
    relative = case.removeprefix('repo:') + '/'
    hashes = {}
    for path in experiment_blocks.source_files(source):
        name = path.relative_to(source).as_posix()
        data = metadata_bytes.pre_catalogue_bytes(path)
        if name == 'README.md':
            data = schema_six_inputs.previous_bytes(relative + name, data)
        if case in estimate_bytes.CASES and name == estimate_bytes.EXPERIMENT:
            data = estimate_bytes.without_category(data)
        hashes[name] = hashlib.sha256(data).hexdigest()
    return hashes


@pytest.mark.parametrize('case', sorted(BASELINE['cases']))
def test_save_matches_the_labelled_pre_move_regression_pin(tmp_path, case, record_property):
    source = restored_source(REFERENCE.inputs()[case], tmp_path)
    expected = BASELINE['cases'][case]
    public_rows = json.loads(
        (ROOT / 'tests/fixtures/e04_t12_public_release/saved-metadata.json').read_text()
    )
    if case in public_rows:
        public = public_rows[case]
        assert public['prior_input_sha256'] == expected['input_sha256'], (
            'the public adaptation must retain every historical input pin'
        )
        assert public['prior_saved_sha256'] == expected['saved_sha256'], (
            'the public adaptation must prove all original saved bytes first'
        )
        expected = public
    # Before: no estimate category. After: exact manual/arpls category, with
    # every prior non-category byte and the complete input/output inventory retained.
    if case in estimate_bytes.CASES:
        expected = estimate_bytes.adapted_pin(
            expected, historical_copy(source, tmp_path / 'manual-input')
        )
    if case in RELATIONS['cases']:
        extension = RELATIONS['cases'][case]
        assert RELATIONS['claim'].startswith('REGRESSION PIN:'), (
            'engine-generated byte identities must explicitly declare a regression claim'
        )
        assert extension['before'] == expected, (
            'the declared model extension must preserve its immutable historical witness'
        )
        allowed = (
            {'analysis/analysis.edi', 'structures/cosio.edi'}
            if 'cosio' in case
            else {'structures/ncaf.edi'}
        )
        assert set(extension['allowed_files']) == allowed, (
            'the declared model extension may change only its relation or follower files'
        )
        for channel in ('input_sha256', 'saved_sha256'):
            after = extension['after_' + channel]
            assert set(after) == set(expected[channel]), (
                'a model extension must preserve the entire historical byte inventory'
            )
            assert all(
                after[name] == expected[channel][name] for name in after if name not in allowed
            ), 'a model extension must preserve every byte outside the declared changed files'
        expected = {
            'input_sha256': extension['after_input_sha256'],
            'saved_sha256': extension['after_saved_sha256'],
        }
        assert_relation_input_hashes(source, tmp_path, case, expected['input_sha256'])
        assert_saved_projection(
            source, tmp_path, rounded_pins(expected['saved_sha256']), case, record_property
        )
        return
    if case == 'repo:docs/user/cli/pd-neut-cwl_pbso4_beba-asymmetry/project':
        assert_pbso4_replacement(source, tmp_path)
        return
    if case.startswith('repo:') and REFERENCE.hashes(source) != expected['input_sha256']:
        reviewed = json.loads(
            (ROOT / 'tests/fixtures/table_display/regression-inputs.json').read_text()
        )
        relative = case.removeprefix('repo:') + '/'
        expected_live = {
            name.removeprefix(relative): digest
            for name, digest in reviewed['files'].items()
            if name.startswith(relative)
        }
        assert expected_live, 'Every adapted input must have a committed reviewed byte witness'
        with zipfile.ZipFile(
            ROOT / 'tests/fixtures/table_display/regression-inputs.zip'
        ) as archive:
            for name, digest in expected_live.items():
                assert hashlib.sha256(archive.read(relative + name)).hexdigest() == digest, (
                    'Reviewed input bytes and the full inventory must retain the committed pin'
                )
        live_source = REFERENCE.inputs()[case]
        live_raw = reviewed_input_hashes(live_source, case)
        assert live_raw == expected_live, (
            'changed live example bytes must equal the complete reviewed pre-catalogue input, '
            'independently of the position of main'
        )
        source = REFERENCE.committed_input(
            ROOT / case.removeprefix('repo:'), tmp_path / 'pre-move'
        )
        if case in estimate_bytes.CASES:
            (source / estimate_bytes.EXPERIMENT).write_bytes(
                metadata_bytes.pre_catalogue_bytes(live_source / estimate_bytes.EXPERIMENT)
            )
        source = current_source(source, tmp_path / 'history')
    assert (
        retained_hashes(
            REFERENCE.legacy_input_hashes(source, case),
            REFERENCE.legacy_input_hashes(source, case, excluded=True),
            expected['input_sha256'],
        )
        == expected['input_sha256']
    ), ' I22 the storage move cannot alter inputs to hide a serialization regression'
    assert_saved_projection(
        source, tmp_path, rounded_pins(expected['saved_sha256']), case, record_property
    )
    if case in estimate_bytes.CASES:
        estimate_bytes.require_saved(
            historical_copy(tmp_path / 'saved', tmp_path / 'manual-output'),
            BASELINE['cases'][case]['saved_sha256'][estimate_bytes.EXPERIMENT],
            expected['saved_sha256'][estimate_bytes.EXPERIMENT],
        )


@pytest.mark.parametrize('case', sorted(EXTENSION['cases']))
def test_new_lif_project_matches_labelled_post_feature_byte_pin(tmp_path, case):
    inputs = REFERENCE.inputs()
    if case in NEW_FIXED_POINTS:
        require_current_input(case, inputs[case])
        # The original corpus and CLI LiF subjects have identical complete pins.
        # Replay that retained input while testing the extended CLI input separately.
        original = 'corpus:lif-xray-s1/project'
        assert (
            EXTENSION['cases'][case]['input_sha256']
            == EXTENSION['cases'][original]['input_sha256']
        ), 'the retained LiF replay must match every original CLI input byte'
        source = restored_source(inputs[original], tmp_path)
    else:
        source = restored_source(inputs[case], tmp_path)
    expected = EXTENSION['cases'][case]
    assert REFERENCE.hashes(source) == expected['input_sha256'], (
        ' post-feature regression pin retains all input bytes and measured files'
    )
    saved = rounded_pins(expected['saved_sha256'])
    assert observe_legacy_pin(source, tmp_path / 'saved', order_reference=saved) == saved, (
        ' post-feature serialization regression pin retains the full saved inventory and bytes'
    )


@pytest.mark.parametrize('damage', ['value', 'row-order', 'missing', 'extra', 'data'])
def test_byte_witness_observes_value_order_inventory_and_measured_files(tmp_path, damage):
    project = tmp_path / 'project'
    project.mkdir()
    model = project / 'project.edi'
    model.write_bytes(b'data_sample\nloop_\n_atom_site.id\n_atom_site.fract_x\na 0.125\nb 0.375\n')
    data = project / 'measured.dat'
    data.write_bytes(b'12.5 31.25 0.75\n13.75 44.5 1.25\n')
    expected = REFERENCE.hashes(project)
    assert set(expected) == {'project.edi', 'measured.dat'}, (
        ' I22 data files belong to the byte witness, not just model metadata'
    )
    if damage == 'value':
        model.write_bytes(model.read_bytes().replace(b'0.125', b'0.126'))
    elif damage == 'row-order':
        model.write_bytes(model.read_bytes().replace(b'a 0.125\nb 0.375', b'b 0.375\na 0.125'))
    elif damage == 'missing':
        model.unlink()
    elif damage == 'extra':
        (project / 'unexpected.edi').write_bytes(b'data_unexpected\n')
    else:
        data.write_bytes(data.read_bytes().replace(b'31.25', b'31.26'))
    assert REFERENCE.hashes(project) != expected, (
        ' I22 a changed value, row order, file inventory or measured byte must be visible'
    )


def require_current_input(case, source):
    retake = example_starts.receipt()['projects'].get(case)
    if retake is not None:
        expected = retake['after']
        if case in INPUT_TRANSITIONS['cases']:
            transition = INPUT_TRANSITIONS['cases'][case]
            assert transition['before']['input_sha256'] == expected, (
                'The current input transition retains the complete committed retake witness'
            )
            expected = transition['after']['input_sha256']
        assert example_starts.project_hashes(source) == expected, (
            'The current fixed-point witness retains the complete committed retake input bytes'
        )
        return
    if case in INPUT_TRANSITIONS['cases']:
        row = INPUT_TRANSITIONS['cases'][case]
        assert INPUT_TRANSITIONS['claim'].startswith('REGRESSION PIN:'), (
            'Recorded project input hashes are labelled regression pins, never correctness oracles'
        )
        before = BASELINE['post_feature_fixed_points'].get(case)
        if case in ADMITTED_CASES:
            before = ADMITTED_CASES[case]
        assert row['before'] == before, (
            'A current-input adaptation retains the complete historical byte witness unchanged'
        )
    expected = NEW_FIXED_POINTS[case]['input_sha256']
    if case in REVIEWED_INPUT_EDITS:
        row = REVIEWED_INPUT_EDITS[case]
        assert row['before'] == expected[row['file']], (
            'Each reviewed input edit binds its exact prior recorded file bytes'
        )
        expected = {**expected, row['file']: row['after']}
        if live_files := row.get('live_files'):
            live_pins = {row['file']: row['after']} | {
                name: entry['sha256'] for name, entry in live_files.items()
            }
            live_hashes = {
                path.relative_to(source).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                for path in source.rglob('*')
                if path.is_file()
            }
            assert live_hashes == live_pins, (
                'Reviewed inputs match the exact live file inventory and contents'
            )
    actual = REFERENCE.hashes(source, historical_banks=True)
    # These separate fixed-point pins already bind the authored current bytes.
    # The historical pre-move assertions still use their original projections.
    current_file = {
        'corpus:si-sepd-ikeda-carpenter/project': 'experiments/sepd.edi',
        'repo:docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/project': 'project.edi',
    }.get(case)
    if current_file is not None:
        actual[current_file] = hashlib.sha256((source / current_file).read_bytes()).hexdigest()
    if case == f'repo:{latp_scan.CASE.as_posix()}/project':
        assert not (source / latp_scan.SCAN_DIR).exists(), (
            'The linked LATP source keeps its scan members outside the project'
        )
        actual.update(
            ((latp_scan.SCAN_DIR / member.name).as_posix(), latp_scan.digest(member.read_bytes()))
            for member in latp_scan.members()
        )
    assert actual == expected, (
        'the current fixed-point witness retains the complete independently recorded input bytes'
    )


@pytest.mark.parametrize('damage', ['value', 'row-order', 'missing', 'extra', 'data'])
def test_extended_lif_input_cannot_escape_its_complete_byte_witness(tmp_path, monkeypatch, damage):
    case = 'repo:docs/user/cli/pd-xray-cwl_lif_single/project'
    inputs = REFERENCE.inputs()
    require_current_input(case, inputs[case])
    changed = tmp_path / 'changed'
    shutil.copytree(inputs[case], changed)
    experiment = changed / 'experiments/cu_ka.edi'
    text = experiment.read_text()
    if damage == 'value':
        experiment.write_text(
            text.replace(
                '_instrument.setup_wavelength_2 1.5444', '_instrument.setup_wavelength_2 1.5451', 1
            )
        )
    elif damage == 'row-order':
        experiment.write_text(text.replace('10 1 0 1\n10.025 2 0 1', '10.025 2 0 1\n10 1 0 1', 1))
    elif damage == 'missing':
        experiment.unlink()
    elif damage == 'extra':
        (changed / 'unexpected.dat').write_text('12.5 31.25 0.75\n')
    else:
        experiment.write_text(text.replace('10.025 2 0 1', '10.025 2 0.375 1', 1))
    assert REFERENCE.hashes(changed) != REFERENCE.hashes(inputs[case]), (
        'each current-input escape must change real scientific or inventory bytes'
    )
    monkeypatch.setattr(REFERENCE, 'inputs', lambda: {**inputs, case: changed})
    with pytest.raises(AssertionError, match='current fixed-point witness'):
        test_new_lif_project_matches_labelled_post_feature_byte_pin(tmp_path / 'replay', case)
    with pytest.raises(AssertionError, match='current fixed-point witness'):
        test_c13_t6_new_projects_have_a_second_save_fixed_point(tmp_path / 'fixed-point', case)


@pytest.mark.parametrize(
    'case',
    POLYNOMIAL_CASES + RELATION_CASES + ADP_AND_SCAN_CASES + sorted(NEW_FIXED_POINTS) + FCJ_CASES,
)
def test_c13_t6_new_projects_have_a_second_save_fixed_point(tmp_path, case):
    inputs = REFERENCE.inputs()
    assert case in inputs, ' every new declared project needs its serialization witness'
    hashes = (
        example_starts.project_hashes
        if case in example_starts.receipt()['projects']
        else REFERENCE.hashes
    )
    before = hashes(inputs[case])
    if case in NEW_FIXED_POINTS:
        require_current_input(case, inputs[case])
    first = tmp_path / 'first'
    second = tmp_path / 'second'
    once = REFERENCE.observe(inputs[case], first, retain_files=True)
    twice = REFERENCE.observe(first, second, retain_files=True)
    assert once == twice, (
        ' canonical serialization must reach a byte-exact fixed point on the second save'
    )
    assert hashes(inputs[case]) == before, (
        ' saving the new projects must preserve every source model and measured-data byte'
    )


def test_c34_t28_live_main_provenance_cannot_hide_changed_scientific_input(
    tmp_path, monkeypatch, record_property
):
    case = 'repo:docs/user/cli/pd-neut-cwl_cosio-d20_start-4/project'
    source = REFERENCE.inputs()[case]
    # The main boundary must reach the live tree before any historical metadata projection.
    test_save_matches_the_labelled_pre_move_regression_pin(
        tmp_path / 'ordinary', case, record_property
    )
    changed = tmp_path / 'changed-input'
    shutil.copytree(source, changed)
    structure = changed / 'structures/cosio.edi'
    text = structure.read_text()
    line = next(line for line in text.splitlines() if line.startswith('_cell.length_a'))
    structure.write_text(text.replace(line, '_cell.length_a 12.375', 1))
    assert structure.read_text() != text, (
        'I22 the provenance escape must really alter a scientific input before saving'
    )
    monkeypatch.setattr(REFERENCE, 'inputs', lambda: {case: changed})
    with pytest.raises(AssertionError, match='changed live example bytes'):
        test_save_matches_the_labelled_pre_move_regression_pin(
            tmp_path / 'damaged', case, record_property
        )


@pytest.mark.parametrize('damage', ['mode', 'method', 'missing', 'duplicate', 'extra', 'value'])
def test_manual_estimate_byte_extension_refuses_rebanked_unrelated_changes(damage):
    before = b'data_hrpt\n\n_background.intensity 37.125\n'
    after = before + estimate_bytes.BLOCK
    old_hash = hashlib.sha256(before).hexdigest()
    estimate_bytes.require_bytes(after, old_hash, hashlib.sha256(after).hexdigest())
    if damage == 'mode':
        after = after.replace(b'manual', b'auto')
    elif damage == 'method':
        after = after.replace(b'arpls', b'snip')
    elif damage == 'missing':
        after = after.replace(b'_background_estimate.method arpls\n', b'')
    elif damage == 'duplicate':
        after += estimate_bytes.BLOCK
    elif damage == 'extra':
        after += b'_background_estimate.width 3.125\n'
    else:
        after = after.replace(b'37.125', b'37.126')
    with pytest.raises(AssertionError, match='manual estimate'):
        estimate_bytes.require_bytes(after, old_hash, hashlib.sha256(after).hexdigest())
