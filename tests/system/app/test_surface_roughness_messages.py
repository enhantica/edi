"""A production Qt fit warns before Save and again after opening the saved project."""

import csv
import json
from pathlib import Path

import edi

from tests.fixtures.surface_roughness.project import (
    PHYSICAL_REASON,
    check_refused_handoff,
    file_coefficient,
    remove_result_point,
    specimen,
)
from tests.system.app.test_edit_history import run_qt


def test_desktop_notices_the_fitted_and_reopened_coefficient(tmp_path):
    source, saved = tmp_path / 'smooth', tmp_path / 'saved'
    reference = specimen(source, 'smooth')
    signed = tmp_path / 'signed'
    signed_saved = tmp_path / 'signed-saved'
    specimen(signed, 'signed')
    paths = {'source': source, 'saved': saved, 'signed': signed, 'signedSaved': signed_saved}
    (tmp_path / 'input.json').write_text(
        json.dumps({name: path.as_uri() for name, path in paths.items()}), encoding='utf-8'
    )
    driver = tmp_path / 'tst_roughness_driver.qml'
    types = Path(__file__).parent.as_uri()
    imports = f'import "{types}" as Cases\n'
    component = 'Cases.RoughnessNoticeCase { mailbox: Qt.resolvedUrl(".") }\n'
    driver.write_text(imports + component, encoding='utf-8')
    run_qt(driver, 'RoughnessNotice::test_fit_and_reopen_warning', tmp_path)
    value = file_coefficient(saved)
    assert value < 0, 'The app persisted the independently expected negative coefficient'
    assert abs(value) <= reference['recovery']['a'], (
        'The saved coefficient is within four errors of the smooth specimen truth'
    )


def test_desktop_reads_the_reopened_physical_scan_result(tmp_path):
    scans = []
    for route in ('sequential', 'joint-series'):
        for signed_point in (1, 2):
            root = tmp_path / f'{route}-{signed_point}'
            specimen(root, 'mixed-outcome', route=route, alternate=signed_point)
            scans.append(resumed_scan_receipt(root, signed_point))
    (tmp_path / 'input.json').write_text(json.dumps({'scans': scans}), encoding='utf-8')
    driver = tmp_path / 'tst_roughness_scan_reader.qml'
    types = Path(__file__).parent.as_uri()
    driver.write_text(
        f'import "{types}" as Cases\n'
        'Cases.RoughnessNoticeCase { mailbox: Qt.resolvedUrl(".") }\n',
        encoding='utf-8',
    )
    run_qt(driver, 'RoughnessNotice::test_read_opposite_scan_outcomes', tmp_path)


def resumed_scan_receipt(root, signed_point):
    edi.Project.load(root).fit()
    ledger = root / 'analysis/results.csv'
    with ledger.open(newline='') as stream:
        (early,) = [
            identity
            for row in csv.DictReader(stream)
            if (identity := next(iter(row.values()))).endswith(('01', '01.xye'))
        ]
    remove_result_point(root, early)
    edi.Project.load(root).fit()
    with ledger.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) == 2, 'The fixture refits the gap before the app opens its saved results'
    quality = [float(row['fit_result.reduced_chi_square']) for row in rows]
    return {
        'location': root.as_uri(),
        'signedPoint': f'{signed_point:02}',
        'quality': [min(quality), max(quality)],
    }


def test_desktop_signed_calculation_and_fit_exports_are_refused(tmp_path):
    inputs = []
    destinations = {}
    for scan in (False, True):
        for fitted in (False, True):
            label = f'{"scan" if scan else "project"}-{"fit" if fitted else "calc"}'
            root = tmp_path / label
            specimen(root, 'signed', route='sequential' if scan else 'single')
            if fitted:
                edi.Project.load(root).fit()
            pattern = tmp_path / f'{label}.csv'
            batch = tmp_path / f'{label}-folder'
            batch.mkdir()
            structure = tmp_path / f'{label}.cif'
            destinations[label + '-shown'] = pattern
            if scan:
                destinations[label + '-batch'] = batch
            elif fitted:
                destinations[label + '-structure'] = structure
            inputs.append({
                'location': root.as_uri(),
                'label': label,
                'scan': scan,
                'fitted': fitted,
                'pattern': pattern.as_uri(),
                'batch': batch.as_uri(),
                'structure': structure.as_uri(),
            })
    root = tmp_path / 'mixed'
    specimen(root, 'mixed-outcome', route='sequential', alternate=1)
    edi.Project.load(root).fit()
    mixed_batch = tmp_path / 'mixed-batch'
    mixed_batch.mkdir()
    destinations['mixed-shown'] = tmp_path / 'mixed.csv'
    destinations['mixed-batch'] = mixed_batch
    inputs.append({
        'location': root.as_uri(),
        'label': 'mixed',
        'scan': True,
        'fitted': True,
        'pattern': destinations['mixed-shown'].as_uri(),
        'batch': mixed_batch.as_uri(),
    })
    (tmp_path / 'input.json').write_text(json.dumps({'exports': inputs}), encoding='utf-8')
    (tmp_path / 'handoffs.jsonl').touch()
    driver = tmp_path / 'tst_roughness_handoff.qml'
    types = Path(__file__).parent.as_uri()
    driver.write_text(
        f'import "{types}" as Cases\n'
        'Cases.RoughnessNoticeCase { mailbox: Qt.resolvedUrl(".") }\n',
        encoding='utf-8',
    )
    run_qt(driver, 'RoughnessNotice::test_signed_pattern_and_structure_handoff', tmp_path)
    check_app_handoffs(tmp_path, destinations)


def check_app_handoffs(tmp_path, destinations):
    receipts = [
        json.loads(line) for line in (tmp_path / 'handoffs.jsonl').read_text().splitlines()
    ]
    assert sorted(row['label'] for row in receipts) == sorted(destinations), (
        'Each project, point, batch and structure export produced its own terminal receipt'
    )
    for row in receipts:
        path = destinations[row['label']]
        if path.is_dir():
            patterns = sorted(path.rglob('*.csv'))
            explanation = row['refused'] + ' ' + row['written']
            assert PHYSICAL_REASON.search(explanation), (
                'The scan batch gives the reason it skipped any independently signed points'
            )
            rejected = (
                ('negative-01',)
                if row['label'] == 'mixed-batch'
                else ('negative-01', 'negative-02')
            )
            assert all(name in explanation for name in rejected), (
                'The scan batch identifies each affected dataset'
            )
            if row['label'] == 'mixed-batch':
                (ordinary,) = patterns
                assert 'negative-02' in ordinary.name, 'Only the physical dataset is exported'
                with ordinary.open(newline='') as stream:
                    csv_rows = list(csv.DictReader(stream))
                assert (
                    max(float(item['intensity_calc_nuclear[alpha]']) for item in csv_rows) > 0
                ), 'The surviving dataset retains the ordinary calculated column and its peak'
            else:
                assert not patterns, 'A wholly signed scan leaves no calculated CSV files'
        else:
            check_refused_handoff(row['refused'], path)
