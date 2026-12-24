"""gate 3: preserve the frozen inventory and all original assertion code.

Only declared structure-link, queued initial-calculation and held-result Save projections apply.
The archive stays unchanged; every other witness remains byte-identical.
"""

import hashlib
import importlib.util
import json
import zipfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]


def expected_blobs(blobs):
    source = ROOT / 'tests/fixtures/c34_t28_baseline/api_witness_adaptation.py'
    spec = importlib.util.spec_from_file_location('witness_adaptation', source)
    adaptation = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(adaptation)
    result = dict(blobs)
    result[adaptation.WITNESS] = adaptation.adapted_blob(blobs[adaptation.WITNESS])
    result[adaptation.GUI_WITNESS] = adaptation.adapted_gui_blob(blobs[adaptation.GUI_WITNESS])
    result[adaptation.SAVE_WITNESS] = adaptation.adapted_save_blob(blobs[adaptation.SAVE_WITNESS])
    return {name: adaptation.later_blob(name, text) for name, text in result.items()}


def frozen_blobs():
    reference = ROOT / 'tests/fixtures/e04_t12_public_release/history'
    manifest = json.loads((reference / 'manifest.json').read_text())['api']
    assert manifest, 'the retained frozen API inventory must not be empty'
    with zipfile.ZipFile(reference / 'api.zip') as archive:
        assert set(archive.namelist()) == set(manifest), (
            'the frozen archive must contain its entire inventory'
        )
        blobs = {name: archive.read(name) for name in manifest}
    for name, data in blobs.items():
        assert hashlib.sha256(data).hexdigest() == manifest[name], (
            'each retained frozen API blob must match its independent pin'
        )
    return blobs


def require_frozen(root, blobs):
    for name, contents in expected_blobs(blobs).items():
        path = root / name
        assert path.is_file(), ' I20 the storage move cannot remove a frozen API witness: ' + name
        assert path.read_bytes() == contents, (
            ' I20 each frozen API witness matches its exact retained bytes or fixture adaptation: '
            + name
        )


def test_pre_move_api_witnesses_and_helpers_stay_byte_unchanged():
    require_frozen(ROOT, frozen_blobs())


@pytest.mark.parametrize('damage', ['edit', 'delete', 'rename'])
def test_frozen_gate_cannot_lose_a_witness_by_discovering_only_live_files(tmp_path, damage):
    # Use the real main-tree inventory, not a second list reconstructed from live files.
    blobs = frozen_blobs()
    for name, contents in expected_blobs(blobs).items():
        target = tmp_path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(contents)
    require_frozen(tmp_path, blobs)
    victim = tmp_path / next(iter(blobs))
    if damage == 'edit':
        victim.write_bytes(victim.read_bytes() + b'\n// changed API witness\n')
    elif damage == 'delete':
        victim.unlink()
    else:
        victim.rename(victim.with_name('renamed_witness.cpp'))
    with pytest.raises(AssertionError, match=r' I20.*frozen API witness'):
        require_frozen(tmp_path, blobs)


@pytest.mark.parametrize('damage', ['predicate', 'message', 'missing-link', 'wrong-link'])
def test_adapted_witness_preserves_assertions_and_its_own_structure_link(tmp_path, damage):
    blobs = frozen_blobs()
    for name, contents in expected_blobs(blobs).items():
        target = tmp_path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(contents)
    require_frozen(tmp_path, blobs)
    victim = tmp_path / 'tests/unit/cpp/test_c34_t27_geometry_edit_freshness.cpp'
    text = victim.read_text()
    changes = {
        'predicate': ('structure.geometry_current()', 'true'),
        'message': (' fixture stored geometry starts current', ' altered geometry starts current'),
        'missing-link': (
            '    structure.name = phase;\n',
            '',
        ),
        'wrong-link': ('structure.name = phase', 'structure.name = "ncaf"'),
    }
    before, after = changes[damage]
    assert before in text, 'the escape attempt must reach the retained witness code'
    victim.write_text(text.replace(before, after, 1))
    with pytest.raises(AssertionError, match=r' I20.*frozen API witness'):
        require_frozen(tmp_path, blobs)


@pytest.mark.parametrize('damage', ['predicate', 'message'])
def test_adaptation_receipt_cannot_repin_changed_assertions(tmp_path, monkeypatch, damage):
    source = ROOT / 'tests/fixtures/c34_t28_baseline/api_witness_adaptation.py'
    spec = importlib.util.spec_from_file_location('witness_escape', source)
    adaptation = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(adaptation)
    receipt = json.loads((source.parent / 'api_witness_adaptation.json').read_text())
    original = frozen_blobs()[adaptation.WITNESS]
    before, after = {
        'predicate': ('structure.geometry_current()', 'true'),
        'message': (' fixture stored geometry starts current', ' altered geometry starts current'),
    }[damage]
    first = receipt['replacements'][0]
    assert before in first['after'], 'the receipt escape reaches an original assertion'
    first['after'] = first['after'].replace(before, after, 1)
    changed = original.decode()
    for replacement in receipt['replacements']:
        changed = changed.replace(replacement['before'], replacement['after'], 1)
    receipt['adapted_sha256'] = hashlib.sha256(changed.encode()).hexdigest()
    (tmp_path / 'api_witness_adaptation.json').write_text(json.dumps(receipt))
    monkeypatch.setattr(adaptation, 'HERE', tmp_path)
    with pytest.raises(AssertionError, match='every original code token'):
        adaptation.adapted_blob(original)


@pytest.mark.parametrize('damage', ['predicate', 'timeout', 'message'])
def test_gui_adaptation_receipt_cannot_repin_a_changed_wait(tmp_path, monkeypatch, damage):
    source = ROOT / 'tests/fixtures/c34_t28_baseline/api_witness_adaptation.py'
    spec = importlib.util.spec_from_file_location('gui_witness_escape', source)
    adaptation = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(adaptation)
    receipt = json.loads((source.parent / 'api_witness_adaptation.json').read_text())
    original = frozen_blobs()[adaptation.GUI_WITNESS]
    before, after = {
        'predicate': ('Probe.computedCurrent(experiment)', 'true'),
        'timeout': ('10000', '999999'),
        'message': ('must await the initial calculation', 'may ignore the initial calculation'),
    }[damage]
    replacement = receipt['gui']['replacement']
    assert before in replacement['after'], 'the GUI receipt escape reaches its named wait property'
    replacement['after'] = replacement['after'].replace(before, after, 1)
    changed = original.decode().replace(replacement['before'], replacement['after'], 1)
    receipt['gui']['adapted_sha256'] = hashlib.sha256(changed.encode()).hexdigest()
    (tmp_path / 'api_witness_adaptation.json').write_text(json.dumps(receipt))
    monkeypatch.setattr(adaptation, 'HERE', tmp_path)
    with pytest.raises(AssertionError, match='only the setup wait'):
        adaptation.adapted_gui_blob(original)


@pytest.mark.parametrize(
    'damage', ['predicate', 'message', 'zero-anchor', 'missing-recompute', 'original-pin']
)
def test_save_adaptation_receipt_cannot_bless_other_witness_changes(tmp_path, monkeypatch, damage):
    source = ROOT / 'tests/fixtures/c34_t28_baseline/api_witness_adaptation.py'
    spec = importlib.util.spec_from_file_location('save_witness_escape', source)
    adaptation = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(adaptation)
    receipt = json.loads((source.parent / 'api_witness_adaptation.json').read_text())
    original = frozen_blobs()[adaptation.SAVE_WITNESS]
    assert (
        adaptation.later_blob(adaptation.SAVE_WITNESS, adaptation.adapted_save_blob(original))
        == (ROOT / adaptation.SAVE_WITNESS).read_bytes()
    ), 'The exact authorized Save projection admits before every receipt-tampering control'
    if damage == 'original-pin':
        receipt['save']['original_sha256'] = '0' * 64
    else:
        index, before, after = {
            'predicate': (2, "'_data.intensity_calc' in edited_file", 'True'),
            'message': (2, 'Save renews a held stale bank', 'Save ignores its held stale bank'),
            'zero-anchor': (1, 'left 0 0', 'left 0 1'),
            'missing-recompute': (2, '    check_computed(destination, edi)\n', ''),
        }[damage]
        edit = receipt['save']['replacements'][index]
        assert before in edit['after'], (
            'The Save escape reaches its exact declared scientific or assertion site'
        )
        edit['after'] = edit['after'].replace(before, after, 1)
        changed = original.decode()
        for replacement in receipt['save']['replacements']:
            changed = changed.replace(replacement['before'], replacement['after'], 1)
        receipt['save']['adapted_sha256'] = hashlib.sha256(changed.encode()).hexdigest()
    (tmp_path / 'api_witness_adaptation.json').write_text(json.dumps(receipt), encoding='utf-8')
    monkeypatch.setattr(adaptation, 'HERE', tmp_path)
    with pytest.raises(AssertionError, match=r'unchanged independent|only declared'):
        adaptation.adapted_save_blob(original)


@pytest.mark.parametrize('witness', ['WITNESS', 'SAVE_WITNESS'])
@pytest.mark.parametrize('damage', ['dropped-condition', 'other-text', 'no-reason'])
def test_later_witness_edits_keep_every_original_condition(tmp_path, monkeypatch, witness, damage):
    source = ROOT / 'tests/fixtures/c34_t28_baseline/api_witness_adaptation.py'
    spec = importlib.util.spec_from_file_location('later_witness', source)
    adaptation = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(adaptation)
    name = getattr(adaptation, witness)
    adapt = {'WITNESS': 'adapted_blob', 'SAVE_WITNESS': 'adapted_save_blob'}[witness]
    projected = getattr(adaptation, adapt)(frozen_blobs()[name])
    assert adaptation.later_blob(name, projected) == (ROOT / name).read_bytes(), (
        'The control starts from the recorded edits that give the live witness'
    )
    records = json.loads((source.parent / 'later_witness_edits.json').read_text())
    record = records[name]
    message = 'keeps every condition'
    if damage == 'dropped-condition':
        condition = {
            'WITNESS': 'current_text.find("_geom_bond.") != std::string::npos',
            'SAVE_WITNESS': "'_data.intensity_calc' in saved_text(project, tmp_path / route)",
        }[witness]
        edit = next((e for e in record['edits'] if condition in e['after']), None)
        if edit is None:
            assert condition in projected.decode(), 'The dropped condition is in the witness'
            edit = {'before': condition, 'after': condition}
            record['edits'].append(edit)
        edit['after'] = edit['after'].replace(
            condition, 'true' if witness == 'WITNESS' else 'True'
        )
    elif damage == 'other-text':
        record['edits'][0]['after'] += '\n'
        message = 'recorded digest'
    else:
        record['reason'] = ' '
        message = 'gives its reason'
    if damage == 'dropped-condition':
        text = projected.decode()
        for item in record['edits']:
            text = text.replace(item['before'], item['after'], 1)
        record['sha256'] = hashlib.sha256(text.encode()).hexdigest()
    (tmp_path / 'later_witness_edits.json').write_text(json.dumps(records))
    monkeypatch.setattr(adaptation, 'HERE', tmp_path)
    with pytest.raises(AssertionError, match=message):
        adaptation.later_blob(name, projected)
