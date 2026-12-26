"""Independently count measured and explicitly unmeasured rows of the runtime table."""

from __future__ import annotations

import importlib.util
from pathlib import Path


def test_inventory_writer_keeps_unmeasured_rows_and_counts_them(tmp_path, monkeypatch, capsys):
    root = Path(__file__).resolve().parents[3]
    spec = importlib.util.spec_from_file_location(
        'e09_t74_bank', root / 'tools/checks/per_pr_runtimes.py'
    )
    bank = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(bank)
    rows = {'tests/unit/py/test_a.py::test_one': 0.012, 'tests/unit/cpp/test_c.cpp::case': 0.019}
    holes = {'tests/unit/py/test_b.py::test_unmeasured': 'prescribed fixture hole'}
    assert bank.inventory_counts(rows, holes) == {
        'python': 2,
        'cpp': 1,
        'measured': 2,
        'unmeasured': 1,
    }, 'The counts include declared holes without manufacturing measurements'
    text = bank.render_manifest(rows, unmeasured=holes)
    assert (
        'UNMEASURED:prescribed fixture hole\ttests/unit/py/test_b.py::test_unmeasured' in text
    ), 'The writer preserves each explicitly unmeasured identity and reason'
    manifest = tmp_path / 'runtimes.tsv'
    manifest.write_text(text)
    assert bank.load_manifest(manifest)[1] == rows and bank.load_unmeasured(manifest) == set(
        holes
    ), 'A written table reads back with the same rows and the same declared holes'

    real_load = bank.load_manifest
    nightly = 'tests/integration/py/test_cif_import_contract.py'
    ordinary = 'tests/unit/py/test_a.py::test_one'
    monkeypatch.setattr(bank, 'MANIFEST', manifest)
    monkeypatch.setattr(bank, 'load_manifest', lambda: (1.0, {ordinary: 0.012}))
    monkeypatch.setattr(bank, 'load_unmeasured', set)
    monkeypatch.setattr(bank, 'load_module_costs', dict)
    monkeypatch.setattr(bank, '_known_missing', lambda: None)
    monkeypatch.setattr(bank, 'parse_breach_baseline', set)
    monkeypatch.setattr(bank, '_marker_deselection_errors', list)
    monkeypatch.setattr(
        bank,
        'collect_nodeids',
        lambda excluded: (
            [ordinary] if nightly in excluded else [ordinary, nightly + '::test_witness']
        ),
    )
    assert bank.check() == 0, (
        'PR audit must not require an optional nightly row or collect the CIF matrix'
    )
    assert 'rows: 1 Python, 0 C++, 0 unmeasured' in capsys.readouterr().out, (
        'The audit prints the counts it takes from the rows, as the table states none'
    )
    monkeypatch.setattr(bank, 'load_manifest', lambda: (1.0, {}))
    assert bank.check() == 1, 'A missing ordinary PR node must still fail the inventory audit'
    retained = {ordinary: 0.012, nightly + '::test_witness': 0.025}
    manifest.write_text(bank.render_manifest(retained))
    assert real_load(manifest)[1] == retained, (
        'Both PR and optional nightly measurements survive a canonical inventory render'
    )
    assert bank._ratchet_errors({nightly + '::test_witness': 1.1}, set()), (
        'A retained nightly measurement must still obey its unchanged integration tier bound'
    )
