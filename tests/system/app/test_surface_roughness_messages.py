"""A production Qt fit warns before Save and again after opening the saved project."""

import csv
import json
import re
import shutil
from decimal import Decimal
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.surface_roughness.project import (
    PHYSICAL_REASON,
    check_refused_handoff,
    coefficient,
    file_coefficient,
    narrow_peak_range,
    register_dataset_handoff,
    remove_result_point,
    specimen,
    stage_scan_gap,
)
from tests.system.app.test_edit_history import run_qt


def test_desktop_notices_the_fitted_and_reopened_coefficient(tmp_path):
    source, saved = tmp_path / 'smooth', tmp_path / 'saved'
    reference = specimen(source, 'smooth')
    signed = tmp_path / 'signed'
    signed_saved = tmp_path / 'signed-saved'
    specimen(signed, 'signed')
    rounded, rounded_saved = tmp_path / 'rounding', tmp_path / 'rounding-saved'
    specimen(rounded, 'rounding-sign')
    paths = {
        'source': source,
        'saved': saved,
        'signed': signed,
        'signedSaved': signed_saved,
        'rounded': rounded,
        'roundedSaved': rounded_saved,
    }
    write_warning_inputs(tmp_path, paths)
    run_notice_case(tmp_path, 'test_fit_and_reopen_warning')
    value = file_coefficient(saved)
    assert value < 0, 'The app persisted the independently expected negative coefficient'
    assert abs(value) <= reference['recovery']['a'], (
        'The saved coefficient is within four errors of the smooth specimen truth'
    )

    check_rounded_fit(rounded_saved)
    check_no_fit_report(tmp_path / 'chart-report')
    check_no_fit_report(tmp_path / 'data-only-report', data_only=True)


def test_desktop_save_warns_when_a_second_reflection_turns_negative(tmp_path):
    new_line = tmp_path / 'rounding-second-line'
    new_line_saved = tmp_path / 'second-line-saved'
    angles = specimen(new_line, 'rounding-second-line')
    write_warning_inputs(
        tmp_path, {'newLine': new_line, 'newLineSaved': new_line_saved}, newLineAngles=angles
    )
    run_deferred_notice_case(
        tmp_path,
        'test_save_reports_the_newly_negative_second_reflection',
        r"'Save reports the newly negative second reflection of the same kind' returned FALSE",
    )


def test_desktop_pdf_chart_qualification_is_searchable(tmp_path):
    stage_no_fit_report(tmp_path)
    run_deferred_notice_case(
        tmp_path,
        'test_signed_calculation_has_searchable_pdf_chart_caption',
        r"'The PDF names the physical qualification on the chart's page' returned FALSE",
    )


def check_no_fit_report(folder, *, data_only=False):
    stage_no_fit_report(folder, data_only=data_only)
    run_notice_case(folder, 'test_signed_calculation_report_charts')


def stage_no_fit_report(folder, *, data_only=False):
    folder.mkdir(exist_ok=True)
    project = folder / 'signed'
    specimen(project, 'signed')
    report = project / 'reports'
    report.mkdir()
    (report / 'report.edi').write_text(
        '_edi.schema_version 3\n_report.html true\n_report.pdf true\n_report.html_offline false\n'
        + ('_report.excluded charts\n' if data_only else '')
    )
    (folder / 'input.json').write_text(
        json.dumps({'signedReport': project.as_uri(), 'dataOnly': data_only})
    )


def run_notice_case(folder, case):
    driver = folder / 'tst_roughness_driver.qml'
    types = Path(__file__).parent.as_uri()
    driver.write_text(
        f'import "{types}" as Cases\n'
        'Cases.RoughnessNoticeCase { mailbox: Qt.resolvedUrl(".") }\n',
        encoding='utf-8',
    )
    run_qt(driver, f'RoughnessNotice::{case}', folder)


def run_deferred_notice_case(folder, case, expected_failure):
    try:
        run_notice_case(folder, case)
    except AssertionError as error:
        if re.search(expected_failure, str(error)):
            pytest.fail(str(error))
        raise


def write_warning_inputs(folder, paths, **details):
    data = {name: path.as_uri() for name, path in paths.items()}
    (folder / 'input.json').write_text(json.dumps({**data, **details}), encoding='utf-8')


def check_rounded_fit(rounded_saved):
    coefficient = file_coefficient(rounded_saved)
    assert coefficient == 0.489997, 'Save rounds the fit across its independent Bragg sine'
    block = gemmi.cif.read_string(
        'data_analysis\n' + (rounded_saved / 'analysis/analysis.edi').read_text()
    ).sole_block()
    if block.find_value('_fit_result.success') == 'true':
        message = block.find_value('_fit_result.message') or ''
        assert re.search(r'pre.rounding|before (?:save )?rounding', message, re.IGNORECASE), (
            'A retained success explicitly describes the fit before the saved curve changed sign'
        )
    else:
        assert block.find_value('_fit_result.stopping_rule') == 'negative_surface_roughness', (
            'The saved outcome agrees with the newly reported negative rounded curve'
        )


def test_desktop_reads_the_reopened_physical_scan_result(tmp_path):
    check_scan_templates_do_not_claim_project_fit(tmp_path / 'project-fit-then-scan')
    check_dataset_fit_then_project_fit(tmp_path / 'fit-owner-handoff')
    scans = []
    for route in ('sequential', 'joint-series'):
        for signed_point in (1, 2):
            root = tmp_path / f'scan-{route}-{signed_point}'
            specimen(root, 'mixed-outcome', route=route, alternate=signed_point)
            scans.append(
                resumed_scan_receipt(
                    root, signed_point, relink=route == 'sequential' and signed_point == 1
                )
            )
    (tmp_path / 'input.json').write_text(json.dumps({'scans': scans}), encoding='utf-8')
    driver = tmp_path / 'tst_roughness_scan_reader.qml'
    types = Path(__file__).parent.as_uri()
    driver.write_text(
        f'import "{types}" as Cases\n'
        'Cases.RoughnessNoticeCase { mailbox: Qt.resolvedUrl(".") }\n',
        encoding='utf-8',
    )
    run_qt(driver, 'RoughnessNotice::test_read_opposite_scan_outcomes', tmp_path)
    check_selectors_and_series_report(tmp_path / 'recorded-fit-readers')


def test_desktop_reads_the_reopened_parametric_series_results(tmp_path):
    series, measures = prepare_saved_series(tmp_path)
    (tmp_path / 'input.json').write_text(
        json.dumps({'seriesResults': {'series': series.as_uri(), 'measures': measures}}),
        encoding='utf-8',
    )
    run_deferred_notice_case(
        tmp_path,
        'test_reopened_parametric_series_results',
        r'The saved series publishes a unique number for /observations\|\(\?:data \)\?points/i\s*'
        r'Actual\s*\(\): 0\s*Expected\s*\(\): 1',
    )


def check_dataset_fit_then_project_fit(folder):
    folder.mkdir()
    source = folder / 'dataset-then-project'
    specimen(source, 'mixed-outcome', route='sequential', alternate=0)
    check_relinked_dataset_fits(folder / 'relink', source)
    (folder / 'input.json').write_text(
        json.dumps({'fitOwnerHandoff': source.as_uri()}), encoding='utf-8'
    )
    (folder / 'earlier.jsonl').touch()
    run_notice_case(folder, 'test_save_single_dataset_fit')
    (earlier,) = map(json.loads, (folder / 'earlier.jsonl').read_text().splitlines())
    register_dataset_handoff(source)
    project = edi.Project.load(source)
    check_non_template_fit_report(project, source, earlier['name'])
    run_dataset_reopen(
        folder / 'historical', source, earlier, 'test_reopen_historical_dataset_fit'
    )
    project.analysis.fitting_mode = 'single'
    coefficient(project).value = 0.8
    fit = project.analysis.fit()
    assert fit.status == edi.FitStatus.NOT_PHYSICAL, (
        'The direct Python fit produces a clearly different physical outcome from the dataset fit'
    )
    project.save()
    record = gemmi.cif.read_string(
        'data_analysis\n' + (source / 'analysis/analysis.edi').read_text()
    ).sole_block()
    assert record.find_value('_fit_result.scope') == 'single', (
        'The subsequent successful save records an ordinary project fit'
    )
    assert record.find_value('_fit_result.exit_reason') == 'not_physical', (
        'The saved project carries the later failed outcome for the reopen check'
    )
    message = gemmi.cif.as_string(record.find_value('_fit_result.message'))
    assert 'negative-02.xye' not in message, (
        'The subsequent project fit does not save the earlier dataset as its owner'
    )
    run_dataset_reopen(folder / 'reopen', source, earlier, 'test_reopen_after_ordinary_fit')


def run_dataset_reopen(reopen, source, earlier, case):
    reopen.mkdir()
    (reopen / 'input.json').write_text(
        json.dumps({'fitOwnerHandoff': source.as_uri(), 'earlier': earlier}), encoding='utf-8'
    )
    run_notice_case(reopen, case)


def check_relinked_dataset_fits(folder, source):
    folder.mkdir()
    different_data = folder / 'other-data'
    shutil.copytree(source / 'experiments/scan', different_data)
    changed_data = different_data / 'negative-02.xye'
    lines = changed_data.read_text().splitlines()
    angle, intensity, uncertainty = lines[-1].split()
    lines[-1] = f'{angle} {Decimal(intensity) + 1} {uncertainty}'
    changed_data.write_text('\n'.join(lines) + '\n')
    cases = []
    for action in ('Link', 'Locate'):
        for same_path in (False, True):
            identity = f'{action.lower()}-{"same" if same_path else "other"}'
            root = folder / identity
            shutil.copytree(source, root)
            data = root / 'experiments/scan' if same_path else different_data
            cases.append({
                'action': identity,
                'project': root.as_uri(),
                'folderUrl': data.as_uri(),
                'folderPath': str(data),
                'locate': action == 'Locate',
            })
    (folder / 'input.json').write_text(json.dumps({'relinkCases': cases}), encoding='utf-8')
    run_notice_case(folder, 'test_relink_clears_the_project_fit')
    for case in cases:
        saved = folder / case['action']
        project = edi.Project.load(saved)
        link = saved / project.analysis.sequential_fit.data_dir
        assert link.resolve() == Path(case['folderPath']).resolve(), (
            f'{case["action"]} saves the actual selected folder before checking its fit state'
        )
        rows = fit_report_rows(project)
        assert any(row['text'] == 'Not fitted yet' for row in rows), (
            f'{case["action"]} leaves the saved project itself without an earlier fit'
        )
        assert not any(
            re.search(
                r'iterations|r\W*w\W*p|weighted profile|goodness of fit',
                row['label'],
                re.IGNORECASE,
            )
            for row in rows
        ), 'The saved report has no agreement or history from the earlier dataset'


def fit_report_rows(project):
    rendered = project.report.as_html(excluded=['charts'])
    match = re.search(
        r'<script(?=[^>]*\bid="edi-report-model")(?=[^>]*\btype="application/json")[^>]*>(.*?)</script>',
        rendered,
        re.DOTALL,
    )
    assert match, 'The HTML report contains its displayed fit record'
    (fit,) = [
        row for row in json.loads(match[1])['analysis_categories'] if row['id'] == 'fit_result'
    ]
    return fit['rows']


def check_non_template_fit_report(project, source, owner):
    rows = fit_report_rows(project)
    named_owner = re.compile(rf'(?<![\w-]){re.escape(owner)}(?:\.xye)?(?![\w-])')
    assert any(named_owner.search(row['text']) for row in rows), (
        'The report names the stored fit of the other dataset'
    )
    assert any(
        re.search(
            r'before rounding|(?:not|without).*?(?:checked|recalculat).*?(?:saved|round)',
            row['text'],
            re.IGNORECASE,
        )
        for row in rows
    ), 'The report says that the historical fit was unchecked on the saved values'
    assert not any(re.search(r'project.s own', row['text'], re.IGNORECASE) for row in rows), (
        'The report attributes history exclusively to the non-template dataset that was fitted'
    )

    stored = gemmi.cif.read_string(
        'data_analysis\n' + (source / 'analysis/analysis.edi').read_text()
    ).sole_block()
    saved = Decimal(stored.find_value('_fit_result.reduced_chi_square'))
    quality_label = r'(?:reduced.*?(?:χ²|chi.square)|goodness of fit)'
    number = r'[-+]?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?'
    (agreement,) = [
        match.group(1)
        for row in rows
        if (
            match := re.search(
                rf'{quality_label}\s*[:=]?\s*({number})',
                row['label'] + ' ' + row['text'],
                re.IGNORECASE,
            )
        )
    ]
    shown = Decimal(agreement)
    assert shown == saved.quantize(shown), (
        'The displayed quality is the saved historical fit value'
    )


def check_scan_templates_do_not_claim_project_fit(folder):
    folder.mkdir()
    ordinary = folder / 'smooth'
    specimen(ordinary, 'smooth')
    project = edi.Project.load(ordinary)
    result = project.fit()
    assert result.success, 'The fixture first finishes a genuine successful ordinary fit'
    project.save()
    source = folder / 'scan-settings'
    specimen(source, 'mixed-outcome', route='sequential', alternate=0)
    shutil.copytree(source / 'experiments/scan', ordinary / 'experiments/scan')
    first = start_scan_on_project_fit(ordinary, 'negative-01.xye')
    changed = folder / 'changed-template'
    shutil.copytree(first, changed)
    second = start_scan_on_project_fit(changed, 'negative-02.xye')
    (folder / 'input.json').write_text(
        json.dumps({
            'projectFitTemplates': [
                {'location': path.as_uri(), 'template': template}
                for path, template in [(first, 'negative-01'), (second, 'negative-02')]
            ]
        }),
        encoding='utf-8',
    )
    run_notice_case(folder, 'test_scan_templates_ignore_project_fit')


def start_scan_on_project_fit(root, template):
    project = edi.Project.load(root)
    project.analysis.sequential_fit.data_dir = 'experiments/scan'
    project.analysis.sequential_fit.file_pattern = '*.xye'
    project.analysis.template_file = template
    project.save()
    analysis = (root / 'analysis/analysis.edi').read_text()
    record = gemmi.cif.read_string('data_analysis\n' + analysis).sole_block()
    for item in ('result_kind', 'scope', 'success'):
        assert record.find_value(f'_fit_result.{item}') is None, (
            'ADR-0154: another template file removes the result of a fit that names no dataset'
        )
    assert record.find_value('_sequential_fit.template_file').endswith(template), (
        'The saved editor action names the intended scan template'
    )
    return root


def check_selectors_and_series_report(folder):
    folder.mkdir()
    independent = folder / 'independent'
    specimen(independent, 'rounding-hides-line', route='independent')
    banks = edi.Project.load(independent)
    banks.analysis.fitting_mode = 'independent'
    assert banks.analysis.fit().status == edi.FitStatus.NOT_PHYSICAL, (
        'The independent selector fixture has one bank with a real physical failure'
    )
    banks.save()
    assert file_coefficient(independent) == 0.489998, (
        'Rounding puts the coefficient of the bank fitted alone below the authored Bragg sine'
    )
    legacy = folder / 'legacy'
    specimen(legacy, 'legacy-factors', route='sequential')
    assert not (legacy / 'analysis/results.csv').exists(), 'The older template has no fitted row'
    legacy_saved = folder / 'legacy-saved'
    edi.Project.load(legacy).save_as(legacy_saved)
    record = gemmi.cif.read_string(
        'data_analysis\n' + (legacy_saved / 'analysis/analysis.edi').read_text()
    ).sole_block()
    assert record.find_value('_fit_result.scope') == 'unknown', (
        'Saving the older fit keeps its ambiguous scope explicit'
    )
    assert gemmi.cif.as_number(record.find_value('_fit_result.prof_wr_factor')) == 0.654, (
        'The legacy scan still carries the authored historical factor after Save'
    )
    assert not (legacy_saved / 'analysis/results.csv').exists(), (
        'The saved legacy scan has no available point rows to reopen'
    )
    group = stage_banked_outcomes(independent, folder / 'banked-outcomes')
    series, measures = prepare_saved_series(folder)
    check_saved_series_report(edi.Project.load(series), measures)
    (folder / 'input.json').write_text(
        json.dumps({
            'readers': {
                'banks': independent.as_uri(),
                'legacy': legacy.as_uri(),
                'legacySaved': legacy_saved.as_uri(),
                'bankGroup': group.as_uri(),
            }
        })
    )
    run_notice_case(folder, 'test_selector_owners')


def prepare_saved_series(folder):
    series = folder / 'series'
    specimen(series, 'parametric-factors')
    aggregate = edi.Project.load(series)
    result = aggregate.fit_joint_scan()
    assert result.status == edi.FitStatus.NOT_PHYSICAL
    assert Path(result.where).name == 'negative-01.xye', 'The signed point decides the outcome'
    assert Path(result.values_of).name == 'negative-02.xye', 'The fit returns the terminal point'
    aggregate.save()
    block = gemmi.cif.read_string(
        'data_analysis\n' + (series / 'analysis/analysis.edi').read_text()
    ).sole_block()
    assert block.find_value('_fit_result.scope') == 'series'
    measures = {
        label: float(block.find_value('_fit_result.' + item))
        for label, item in [
            ('iterations', 'iterations'),
            ('observations', 'n_data_points'),
            ('free', 'n_free_parameters'),
            ('quality', 'reduced_chi_square'),
        ]
    }
    assert measures['iterations'] > 0 and measures['observations'] > 0
    return series, measures


def stage_banked_outcomes(independent, root):
    shutil.copytree(independent, root)
    folder = root / 'experiments'
    blocks = []
    for bank in ('bank', 'reference'):
        path = folder / f'{bank}.edi'
        header, body = path.read_text().split('\n', 1)
        blocks.append(f'{header}\n_edi.dataset_id paired\n{body}')
        path.unlink()
    (folder / 'paired-banks.edi').write_text('\n'.join(blocks))
    file = root / 'analysis/analysis.edi'
    document = gemmi.cif.read_string('data_analysis\n' + file.read_text())
    block = document.sole_block()
    outcomes = block.find('_fit_result_bank.', ['experiment_id', 'exit_reason'])
    assert {row[0] for row in outcomes} == {'bank', 'reference'}, (
        'The saved fit has individual records for the two bank blocks'
    )
    for row in outcomes:
        row[1] = 'max_iter' if row[0] == 'bank' else 'not_physical'
    file.write_text(document.as_string().split('\n', 1)[1])
    return root


def check_saved_series_report(project, measures):
    rows = fit_report_rows(project)
    labels = {
        'iterations': 'Iterations, whole series',
        'observations': 'Points, whole series',
        'free': 'Free parameters, whole series',
        'quality': 'Reduced χ², whole series',
    }
    for key, label in labels.items():
        (metric,) = [entry for entry in rows if entry['label'] == label]
        shown = Decimal(metric['text'])
        saved = Decimal(str(measures[key]))
        if key == 'quality':
            assert saved.quantize(shown) == shown, 'Series quality matches at written precision'
        else:
            assert saved == shown, f'The report shows the series own {key}'
    assert not any(re.search(r'\bRwp\b|R.w.p.', row['label'], re.IGNORECASE) for row in rows), (
        'The whole-series summary has no point Rwp'
    )


def resumed_scan_receipt(root, signed_point, *, relink=False):
    edi.Project.load(root).analysis.fit()
    ledger = root / 'analysis/results.csv'
    with ledger.open(newline='') as stream:
        (early,) = [
            identity
            for row in csv.DictReader(stream)
            if (identity := next(iter(row.values()))).endswith(('01', '01.xye'))
        ]
    continued = root.with_name(root.name + '-python-resume')
    stage_scan_gap(root, continued, early)
    edi.Project.load(continued).analysis.fit()
    ledger = continued / 'analysis/results.csv'
    with ledger.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) == 2, 'The fixture refits the gap before the app opens its saved results'
    quality = [float(row['fit_result.reduced_chi_square']) for row in rows]
    point_name = f'{signed_point:02}'
    if 'file_path' in rows[0]:
        point_name = f'negative-{point_name}'
    receipt = {
        'location': continued.as_uri(),
        'signedPoint': point_name,
        'quality': [min(quality), max(quality)],
    }
    if relink:
        receipt['relinkFolder'] = str(continued / 'experiments/scan')
    return receipt


def test_desktop_signed_calculation_and_fit_exports_are_refused(tmp_path):
    inputs = []
    destinations = {}
    for scan in (False, True):
        for fitted in (False, True):
            label = f'{"scan" if scan else "project"}-{"fit" if fitted else "calc"}'
            root = tmp_path / label
            specimen(root, 'signed', route='sequential' if scan else 'single')
            if fitted:
                edi.Project.load(root).analysis.fit()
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
    edi.Project.load(root).analysis.fit()
    mixed_batch = tmp_path / 'mixed-batch'
    mixed_batch.mkdir()
    destinations['mixed-shown'] = tmp_path / 'mixed.csv'
    destinations['mixed-batch'] = mixed_batch
    destinations['mixed-structure'] = tmp_path / 'mixed.cif'
    inputs.append({
        'location': root.as_uri(),
        'label': 'mixed',
        'scan': True,
        'fitted': True,
        'pattern': destinations['mixed-shown'].as_uri(),
        'batch': mixed_batch.as_uri(),
        'structure': destinations['mixed-structure'].as_uri(),
    })
    add_hidden_inversion_export(tmp_path, inputs, destinations, 'masked')
    add_hidden_inversion_export(tmp_path, inputs, destinations, 'rounded')
    live = tmp_path / 'live'
    specimen(live, 'mixed-outcome', route='sequential', alternate=1)
    edi.Project.load(live).analysis.fit()
    with (live / 'analysis/results.csv').open() as stream:
        (_, second) = [next(iter(row.values())) for row in csv.DictReader(stream)]
    remove_result_point(live, second)
    destinations['live-pattern'] = tmp_path / 'live.csv'
    destinations['live-structure'] = tmp_path / 'live.cif'
    live_request = {
        'source': live.as_uri(),
        'pattern': destinations['live-pattern'].as_uri(),
        'structure': destinations['live-structure'].as_uri(),
    }
    (tmp_path / 'input.json').write_text(
        json.dumps({'exports': inputs, 'live': live_request}), encoding='utf-8'
    )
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
    check_selected_single_fit_handoff(tmp_path / 'selected-bank')


def check_selected_single_fit_handoff(folder):
    folder.mkdir()
    source, saved = folder / 'joint', folder / 'saved'
    bad, good = folder / 'bad.csv', folder / 'good.csv'
    specimen(source, 'rounding-hides-line', route='one-bank')
    (folder / 'input.json').write_text(
        json.dumps({
            'selectedBank': {
                'source': source.as_uri(),
                'saved': saved.as_uri(),
                'bad': bad.as_uri(),
                'good': good.as_uri(),
            }
        })
    )
    (folder / 'handoffs.jsonl').touch()
    run_notice_case(folder, 'test_selected_single_fit_does_not_inherit_the_other_bank')
    assert file_coefficient(saved) == 0.489998, (
        'Rounding puts the coefficient of the bank fitted alone below the authored Bragg sine'
    )
    receipts = {
        row['label']: row
        for row in map(json.loads, (folder / 'handoffs.jsonl').read_text().splitlines())
    }
    assert receipts.keys() == {'selected-single-bad', 'selected-single-good'}
    check_refused_handoff(receipts['selected-single-bad']['refused'], bad)
    assert receipts['selected-single-good']['written']
    with good.open(newline='') as stream:
        values = list(csv.DictReader(stream))
    assert values and 'intensity_calc' in values[0], (
        'The separate physical bank retains a usable calculated pattern after reopening'
    )


def add_hidden_inversion_export(folder, cases, destinations, label):
    root = folder / label
    specimen(root, 'signed' if label == 'masked' else 'rounding-hides-line')
    bank = root / 'experiments/bank.edi'
    if label == 'masked':
        narrow_peak_range(root)
    project = edi.Project.load(root)
    assert not project.fit().success, 'The independently inverted line first produces a failed fit'
    project.save()
    if label == 'masked':
        bank.write_text(
            bank.read_text() + '\nloop_\n_excluded_region.id\n_excluded_region.start\n'
            '_excluded_region.end\nhide-inversion 58.0 59.4\n'
        )
    else:
        assert file_coefficient(root) == 0.489998, (
            'The saved coefficient now falls below the independently placed Bragg sine'
        )
    destinations[label + '-shown'] = folder / f'{label}.csv'
    destinations[label + '-structure'] = folder / f'{label}.cif'
    cases.append({
        'location': root.as_uri(),
        'label': label,
        'scan': False,
        'fitted': True,
        'pattern': destinations[label + '-shown'].as_uri(),
        'structure': destinations[label + '-structure'].as_uri(),
    })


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
            skipped = f'{len(rejected)} datasets could not be calculated; the first, {rejected[0]}'
            assert skipped in explanation, (
                'The scan batch counts the affected datasets and names the first'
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
        elif row['label'].startswith('live-') and re.search(
            r'(?:fit.{0,30}running|wait.{0,40}fit|fit.{0,30}finish)', row['refused'], re.IGNORECASE
        ):
            assert not path.exists(), 'A live export refused during fitting leaves no file'
        else:
            check_refused_handoff(row['refused'], path)
