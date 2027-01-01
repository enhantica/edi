"""Gate 8 exercises the production reachability check with planted source files."""

import importlib.util
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]


@pytest.fixture(scope='module')
def access_check():
    path = ROOT / 'tools/checks/no_isodistort_access.py'
    assert path.is_file(), 'The product declares its offline ISODISTORT reachability gate'
    spec = importlib.util.spec_from_file_location('offline_access_gate', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.mark.parametrize(
    'relative',
    ['core/src/probe.cpp', 'lib/edi/probe.py', 'app/src/probe.cpp', 'app/qml/Probe.qml'],
)
def test_product_service_call_is_rejected(access_check, tmp_path, relative):
    path = tmp_path / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('client.post("https://iso.byu.edu/isodistortform.php", data)\n')
    failures = access_check.sites(tmp_path)
    expected_site = f'{path.relative_to(tmp_path)}:1: '
    assert any(item.startswith(expected_site) for item in failures), (
        'A service request in every product language reaches the rejection gate'
    )


def test_other_services_and_provenance_remain_allowed(access_check, tmp_path):
    for relative in ('lib/edi/_collection.py', 'app/src/online_fetch.cpp'):
        path = tmp_path / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('client.get("https://www.crystallography.net/cod/")\n')
    for relative in ('tools/isodistort/nightly.py', 'docs/isodistort.md', 'data/PROVENANCE.md'):
        path = tmp_path / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('https://iso.byu.edu/isodistortform.php\n')
    assert access_check.sites(tmp_path) == [], (
        'Other collection services and reference citations remain permitted'
    )


@pytest.mark.live_examples('The search covers every file of the product, its examples included.')
@pytest.mark.parametrize('area', ['core', 'lib', 'app'])
def test_current_product_has_no_service_access(access_check, monkeypatch, area):
    monkeypatch.setattr(access_check, 'GATED', (area,))
    assert access_check.sites(ROOT) == [], (
        'The shipped library and application contain no ISODISTORT service access'
    )
