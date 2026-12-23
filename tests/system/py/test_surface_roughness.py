"""The edi fit and file boundaries preserve experiment-owned roughness."""

import csv
import json
import math
import os
import re
import shutil
import subprocess
import sys
import warnings
from contextlib import contextmanager
from decimal import Decimal
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.conftest import crysta_reference_prefix
from tests.fixtures.online_links.hdf5 import h5dump
from tests.fixtures.read_access import deny_windows_replacement
from tests.fixtures.surface_roughness.project import (
    PHYSICAL_REASON,
    SCAN_LEDGER_FILES,
    check_refused_handoff,
    coefficient,
    file_coefficient,
    register_pattern_checkpoint,
    remove_result_point,
    specimen,
    stage_scan_gap,
    standalone_command,
)

TAG = '_surface_roughness.pitschke_a'
RANGE = r'\[0(?:\.0+)?,\s*1(?:\.0+)?\]'
REOPENED_TAG = 'bank.surface_roughness.pitschke_a'


def at_written_precision(value, written):
    recorded = Decimal(written)
    return recorded.is_finite() and Decimal(str(value)).quantize(recorded) == recorded


def relevant(output, *, reopened=False):
    tag = REOPENED_TAG if reopened else TAG
    return [line for line in output.splitlines() if tag in line and 'range' in line]


def observed_messages(capfd, caught):
    terminal = capfd.readouterr()
    return terminal.out + terminal.err + '\n' + '\n'.join(str(item.message) for item in caught)


def check_notice(line, value, *, reopened=False):
    assert re.search(RANGE, line), 'The message gives the physical limits of the coefficient'
    tag = REOPENED_TAG if reopened else TAG
    token = re.search(rf'{re.escape(tag)}\s*=\s*(-[0-9.eE+-]+)', line)
    assert token, 'The message includes the signed value beside the exact coefficient name'
    assert float(token[1]) == pytest.approx(value, rel=0.03), (
        'The value in the message agrees with the retained coefficient'
    )
    if reopened:
        assert 'loaded as saved' in line, 'Opening identifies the previously saved coefficient'
    else:
        assert 'bank' in line, 'The terminal fit notice identifies the fitted experiment'


@pytest.mark.parametrize('route', ['single', 'joint'])
def test_overlap_uses_one_fitted_pair_per_experiment(tmp_path, route):
    root = tmp_path / f'overlap-{route}'
    reference = specimen(root, 'overlap', route=route, alternate=True)
    loaded = edi.Project.load(root)
    result = loaded.analysis.fit()
    assert result.success, 'The overlapping phases complete one fit on the authored data'
    assert result.reduced_chi_square <= reference['max_chi_square'], (
        'The residual is within the independent observation noise'
    )
    for name in ('bank', 'second') if route == 'joint' else ('bank',):
        expected = reference['joint'][name] if route == 'joint' else reference
        bank = loaded.experiments[name]
        fitted = {
            'scale': bank.linked_structures['alpha'].scale,
            'second_scale': bank.linked_structures['beta'].scale,
            'background': bank.background[0].intensity,
            'b_iso': loaded.structures['alpha'].atom_sites[0].adp_iso,
            'a': coefficient(loaded, name),
            'b': coefficient(loaded, name, letter='b'),
        }
        for field, parameter in fitted.items():
            assert parameter.value == pytest.approx(
                reference['truth'][field], abs=expected['recovery'][field]
            ), f'The shared fit recovers the independent {field} truth in {name}'
            assert parameter.uncertainty == pytest.approx(expected['sigma'][field], rel=0.25), (
                f'The covariance has one independently constrained {field} column in {name}'
            )


@pytest.mark.parametrize(
    ('inactive', 'active', 'case'),
    [
        ('suortti', 'pitschke', 'pitschke'),
        ('pitschke', 'suortti', 'suortti'),
        ('suortti', 'none', 'smooth_free'),
        ('pitschke', 'none', 'smooth_free'),
    ],
)
def test_inactive_free_flags_survive_both_switches_without_affecting_fit(
    tmp_path, inactive, active, case
):
    root = tmp_path / f'switch-{case}'
    reference = specimen(root, case)
    loaded = edi.Project.load(root)
    experiment = loaded.experiments['bank']
    experiment.surface_roughness_type = inactive
    for letter, value in [('a', 0.21), ('b', 0.06)]:
        entry = coefficient(loaded, letter=letter)
        entry.value = value
        entry.free = True
    experiment.surface_roughness_type = active
    result = loaded.analysis.fit()
    assert result.success, 'An inactive free flag does not refuse the next ordinary fit'
    assert result.reduced_chi_square <= reference['max_chi_square'], (
        'The next fit recovers the measured profile within its frozen noise'
    )
    scale = experiment.linked_structures['alpha'].scale
    assert scale.value == pytest.approx(
        reference['truth']['scale'], abs=reference['recovery']['scale']
    ), 'The next fit recovers the independent scale'
    if active != 'none':
        for letter in ('a', 'b'):
            assert coefficient(loaded, letter=letter).value == pytest.approx(
                reference['truth'][letter], abs=reference['recovery'][letter]
            ), f'The next fit recovers the visible coefficient {letter}'
    experiment.surface_roughness_type = inactive
    for letter, value in [('a', 0.21), ('b', 0.06)]:
        entry = coefficient(loaded, letter=letter)
        assert entry.free, 'Going back to the original model restores its free flag'
        assert entry.value == pytest.approx(value, rel=0, abs=0), (
            'The hidden coefficient kept its exact original value through the fit'
        )


@pytest.mark.parametrize('contribution', ['zero_scale', 'disabled'])
def test_background_calculates_without_a_contributing_phase(tmp_path, contribution):
    root = tmp_path / 'background'
    specimen(root, 'smooth')
    loaded = edi.Project.load(root)
    experiment = loaded.experiments['bank']
    # The held b is zero. A painted reflection would encounter a singular normaliser.
    coefficient(loaded).value = 1
    link = experiment.linked_structures['alpha']
    if contribution == 'zero_scale':
        link.scale.value = 0
        link.scale.free = False
    else:
        link.enabled = False
    loaded.analysis.calculate()
    np.testing.assert_array_equal(
        np.asarray(experiment.data.intensity_calc),
        np.full(len(experiment.data.two_theta), 9.0),
    )
    link.enabled = True
    link.scale.value = 1
    with pytest.raises((ValueError, RuntimeError), match=r'(?is)(?=.*roughness)(?=.*pitschke)'):
        loaded.analysis.calculate()

    data = edi.PdCwlData(
        two_theta=[35.0, 36.0], intensity_meas=[2.0, 3.0], intensity_meas_su=[1.0, 1.0]
    )
    assert data.calculated_not_physical is None, (
        'Standalone measurements with no calculation carry no verdict about a curve'
    )


def check_signed_warning(output):
    (line,) = [
        line for line in output.splitlines() if 'crysta.domain.surface_roughness_negative' in line
    ]
    assert "experiment 'bank'" in line, 'The signed-factor warning identifies the experiment'
    assert re.search(r'pitschke_a\s*=\s*0\.5\b', line), (
        'The fitted strength is present in the signed-factor warning'
    )
    assert re.search(r'pitschke_b\s*=\s*0\b', line), (
        'The held thickness is present in the signed-factor warning'
    )
    angle = re.search(r'2theta\s+([0-9.]+)', line)
    assert angle, 'The warning gives the lowest inverted Bragg angle'
    assert float(angle[1]) == pytest.approx(math.degrees(2 * math.asin(0.49)), abs=0.01), (
        'The warning gives the independently calculated cubic angle'
    )


def check_saved_signed_fit(root):
    analysis = (root / 'analysis/analysis.edi').read_text()
    record = gemmi.cif.read_string('data_analysis\n' + analysis).sole_block()
    assert record.find_value('_fit_result.success') == 'false', (
        'The saved analysis preserves the unsuccessful physical outcome'
    )
    assert record.find_value('_fit_result.exit_reason') == 'not_physical', (
        'The saved analysis preserves the physical fit status before calculating'
    )
    assert record.find_value('_fit_result.stopping_rule') == 'negative_surface_roughness', (
        'The saved analysis preserves the specific terminal reason'
    )
    return record


def check_signed_python(root, saved, capfd):
    specimen(root, 'signed')
    loaded = edi.Project.load(root)
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        result = loaded.fit()
    assert not result.success, 'A fit with an inverted reflection is unsuccessful'
    assert result.status == edi.FitStatus.NOT_PHYSICAL, (
        'The Edi Python result distinguishes a terminal physical failure'
    )
    assert result.stopping_rule == 'negative_surface_roughness', (
        'The result names the reason for the terminal physical failure'
    )
    check_signed_warning(observed_messages(capfd, caught))
    loaded.save_as(saved)
    check_saved_signed_fit(saved)
    capfd.readouterr()
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        reopened = edi.Project.load(saved)
        reopened.analysis.calculate()
    check_signed_warning(observed_messages(capfd, caught))
    report = saved / 'reports/signed.cif'
    reopened.report.save_cif(report)
    blocks = gemmi.cif.read_file(str(report))
    (record,) = [block for block in blocks if block.find_value('_edi_fit_result.exit_reason')]
    assert record.find_value('_edi_fit_result.success') == 'false'
    assert record.find_value('_edi_fit_result.exit_reason') == 'not_physical'
    assert record.find_value('_edi_fit_result.stopping_rule') == 'negative_surface_roughness'
    bank = reopened.experiments['bank']
    signed = np.asarray(bank.data.intensity_calc).copy()
    baseline = bank.background[0].intensity.value
    bank.surface_roughness_type = 'none'
    reopened.analysis.calculate()
    plain = np.asarray(bank.data.intensity_calc)
    assert np.max(plain) > baseline, 'The reopened phase really paints the reference line'
    np.testing.assert_allclose(
        signed, baseline - (2 / 49) * (plain - baseline), atol=2e-10, rtol=2e-10
    )


def check_signed_scan(root):
    specimen(root, 'signed', route='sequential')
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    result = project.fit_sequential()
    assert result.status == edi.FitStatus.NOT_PHYSICAL
    assert result.stopping_rule == 'negative_surface_roughness'
    with (root / 'analysis/results.csv').open() as stream:
        points = list(csv.DictReader(stream))
    assert [row['fit_result.termination'] for row in points] == ['not_physical'] * 2
    register_pattern_checkpoint(root, ())
    resumed = edi.Project.load(root).fit()
    assert resumed.status == edi.FitStatus.NOT_PHYSICAL
    assert resumed.stopping_rule == 'negative_surface_roughness'
    saved = root / 'reports/scan.html'
    project.report.save_html(saved, offline=False)
    embedded = re.search(
        r'<script(?=[^>]*\bid="edi-report-model")(?=[^>]*\btype="application/json")[^>]*>(.*?)</script>',
        saved.read_text(),
        re.DOTALL,
    )
    assert embedded, 'The HTML embeds the scan report data'
    report = json.loads(embedded[1])
    (fit,) = [row for row in report['analysis_categories'] if row['id'] == 'fit_result']
    assert any(
        re.search(r'not.physical|negative.surface.roughness', row['text'], re.IGNORECASE)
        for row in fit['rows']
    ), 'The exported scan fit result identifies the physical failure'
    assert result.patterns_saved == 0, 'Neither signed point is published as a calculated CSV'
    assert PHYSICAL_REASON.search(result.patterns_problem), (
        'The scan reports why it declined the signed pattern exports'
    )
    assert all(f'negative-{point:02}' in result.patterns_problem for point in (1, 2)), (
        'The scan names each independently affected point in the refusal'
    )
    assert not list((root / 'analysis/patterns').glob('*.csv')), (
        'The signed fit has no unqualified calculated CSV on disk'
    )
    check_retirement_retries_after_access_returns(root.parent / 'retry-retirement')
    check_iteration_limit_leaves_no_pattern(root.parent / 'iteration-limit')
    check_crysta_retires_edi_patterns(root.parent / 'engine-pattern-handoff')
    check_previous_pass_pattern(root.parent / 'previous-pass', root)
    check_previous_pass_pattern(root.parent / 'blocked-removal', root, obstruction='nonempty')
    check_previous_pass_pattern(root.parent / 'empty-directory', root, obstruction='empty')
    check_previous_pass_pattern(root.parent / 'refused-fit-row', root, refused_fit=True)
    check_notes_only_point_retires_its_patterns(root.parent / 'notes-only')
    check_notes_only_point_retires_its_patterns(root.parent / 'missing-companion', missing=True)
    for adapted in (False, True):
        folder = root.parent / (
            'adapter-missing-with-history' if adapted else 'missing-with-history'
        )
        check_notes_only_point_retires_its_patterns(
            folder, missing=True, keep_rows=True, adapted=adapted
        )
    check_unavailable_patterns_directory(root.parent / 'inaccessible-patterns')
    check_already_noted_missing_companion(root.parent / 'noted-missing-companion')
    check_already_noted_missing_companion(root.parent / 'capitalised-companion-note', upper=True)
    check_nonround_joint_scan_keeps_patterns(root.parent / 'nonround-joint')
    check_colliding_pattern_ownership(root.parent / 'colliding-pattern-names')


def check_iteration_limit_leaves_no_pattern(root):
    specimen(root, 'mixed-outcome', route='sequential', alternate=0)
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    roughness = coefficient(project)
    roughness.value = 0.4
    roughness.free = True
    project._minimizer_max_iterations = 1
    outcome = project.fit_sequential()
    assert outcome.status == edi.FitStatus.MAX_ITER, (
        'The one-iteration limit, rather than a physical refusal, ended the scan'
    )
    with (root / 'analysis/results.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert {row['fit_result.termination'] for row in rows} == {'max_iter_exhausted'}, (
        'Both physical points committed an iteration-limit result'
    )
    assert len(rows) == 2 and all(row['fit_result.iterations'] == '1' for row in rows), (
        'Each point reached exactly the independently set limit'
    )
    assert outcome.patterns_saved == 0, 'Unsuccessful physical fits publish no pattern files'
    assert not list((root / 'analysis/patterns').glob('*.csv')), (
        'The user finds no automatic CSV for either iteration-limited point'
    )


def check_crysta_retires_edi_patterns(root):
    specimen(root, 'mixed-outcome', route='sequential', alternate=0)
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    assert project.fit_sequential().patterns_saved == 2, 'Edi really wrote two earlier curves'
    folder = root / 'analysis/patterns'
    expected = {f'negative-{index:02}.xye.csv' for index in (1, 2)}
    assert {path.name for path in folder.glob('*.csv')} == expected, (
        'The handoff starts with both active source-named Edi patterns'
    )
    unrelated = folder / 'hand-written.csv'
    unrelated.write_bytes(b'owner supplied this file\n')
    ledger = root / 'analysis/results.csv'
    with ledger.open(newline='') as stream:
        reader = csv.DictReader(stream)
        columns, rows = reader.fieldnames, list(reader)
    # A deliberately different old saved value proves the native command really replaces the row.
    rows[0]['bank.background.constant.intensity'] = '777'
    with ledger.open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=columns, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)
    register_pattern_checkpoint(root, folder.glob('*.csv'))
    cli = crysta_reference_prefix() / 'bin' / ('crysta.exe' if os.name == 'nt' else 'crysta')
    process = subprocess.run(
        [str(cli), 'fit', str(root), '--verbosity', 'compact'],
        check=False,
        capture_output=True,
        text=True,
        timeout=30,
    )
    assert process.returncode == 0 and 'status=done' in process.stdout, (
        'The installed matching Crysta command completes a real fresh scan: ' + process.stderr
    )
    first = scan_point_record(root, 'experiments/scan/negative-01.xye')
    assert first and float(first['bank.background.constant.intensity']) == pytest.approx(9), (
        'Crysta replaced the old row with its fit to the independently authored background'
    )
    assert {path.name for path in folder.glob('*.csv')} == {unrelated.name}, (
        'Crysta retires the earlier Edi curves and leaves only the user-owned file'
    )
    assert unrelated.read_bytes() == b'owner supplied this file\n', (
        'The cross-product handoff leaves the unrelated file byte-identical'
    )


def notes_only_scan(root, *, missing=False, keep_rows=False, adapted=False, upper=False):
    specimen(root, 'mixed-outcome', route='joint-series', alternate=1)
    scan = root / 'experiments/scan'
    (scan / 'negative-01.xye').write_bytes((scan / 'negative-02.xye').read_bytes())
    if adapted:
        # A surviving upper-case extension takes Edi's case-aware SDK listing path.
        capitalise_scan_extension(scan / 'positive-01.xye')
    if upper:
        capitalise_scan_extension(scan / 'positive-02.xye')
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    assert project.fit_sequential().patterns_saved == 4, (
        'The earlier pass publishes both banks of both points'
    )
    with (root / 'analysis/results.csv').open() as stream:
        (_, second) = [row['point'] for row in csv.DictReader(stream)]
    companion = scan / ('positive-02.XYE' if upper else 'positive-02.xye')
    if missing:
        companion.unlink()
    else:
        rows = np.loadtxt(companion)
        rows[:, 1] = 0
        np.savetxt(companion, rows, fmt='%.12g')
    if keep_rows:
        for name in ('results.csv', 'results_experiments.csv'):
            with (root / 'analysis' / name).open(newline='') as stream:
                assert any(row['point'] == second for row in csv.DictReader(stream)), (
                    'The incomplete point still has its original fitted rows at resume'
                )
    else:
        remove_result_point(root, second)
    return second


def check_notes_only_point_retires_its_patterns(
    root, *, missing=False, keep_rows=False, adapted=False
):
    second = notes_only_scan(root, missing=missing, keep_rows=keep_rows, adapted=adapted)
    folder = root / 'analysis/patterns'
    earlier = list(folder.glob(f'*-{second[-2:]}.*.csv'))
    assert len(earlier) == 2, 'The failing point owns two real earlier CSVs'
    retained = {file: file.read_bytes() for file in folder.glob('*.csv') if file not in earlier}
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    project.fit_sequential()
    check_notes_only_scan_point(root, second, missing=missing)
    for artifact in earlier:
        assert not artifact.exists(), 'A finalized notes-only point retires its own previous CSV'
    for artifact, contents in retained.items():
        assert artifact.read_bytes() == contents, 'The other point keeps each of its original CSVs'


def check_notes_only_scan_point(root, second, *, missing=False):
    with (root / 'analysis/results.csv').open() as stream:
        points = {row['point'] for row in csv.DictReader(stream)}
    assert second not in points, 'The pre-step refusal has no fitted result row'
    with (root / 'analysis/results_experiments.csv').open(newline='') as stream:
        assert all(row['point'] != second for row in csv.DictReader(stream)), (
            'The incomplete point also loses its obsolete per-experiment result rows'
        )
    with (root / 'analysis/scan-notes.csv').open() as stream:
        refusal = [
            row['refusal']
            for row in csv.DictReader(stream)
            if row['refusal']
            and (
                'positive-02' in row['file_path']
                or (missing and 'negative-02' in row['file_path'])
            )
        ]
    assert refusal, 'The incomplete point is finalized with a named diagnostic note'
    if missing:
        assert any(
            re.search(r'missing|no file|incomplete|not found', item, re.IGNORECASE)
            for item in refusal
        ), 'The finalized note explains the missing companion file'


def capitalise_scan_extension(old):
    capitalised = old.with_suffix('.XYE')
    case_change = old.with_suffix('.case-change')
    old.rename(case_change)
    case_change.rename(capitalised)
    assert capitalised.name in {path.name for path in old.parent.iterdir()}, (
        'The directory listing preserves the admitted upper-case extension'
    )


def check_already_noted_missing_companion(root, *, upper=False):
    point = notes_only_scan(root, adapted=upper, upper=upper)
    name = 'positive-02.XYE' if upper else 'positive-02.xye'
    existing = edi.Project.load(root)
    existing.analysis.sequential_fit.save_patterns = True
    existing.fit_sequential()
    check_notes_only_scan_point(root, point)
    notes = root / 'analysis/scan-notes.csv'
    with notes.open(newline='') as stream:
        assert any(row['file_path'].endswith(name) for row in csv.DictReader(stream)), (
            'The companion about to disappear has its own saved note'
        )
    retained = (root / 'analysis/results.csv').read_bytes()
    (root / 'experiments/scan' / name).unlink()
    resumed = edi.Project.load(root)
    resumed.analysis.sequential_fit.save_patterns = True
    resumed.fit_sequential()
    with notes.open(newline='') as stream:
        assert any(
            '02' in row['file_path'] and row['refusal'] for row in csv.DictReader(stream)
        ), 'The point still has a named refusal after a previously noted companion disappears'
    assert (root / 'analysis/results.csv').read_bytes() == retained, (
        'Recognizing the disappeared noted companion preserves the other fit'
    )


def check_nonround_joint_scan_keeps_patterns(root):
    specimen(root, 'mixed-outcome', route='joint-series', alternate=0)
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    fit = project.fit_sequential()
    assert fit.status == edi.FitStatus.DONE, 'Both independently physical joint points complete'
    with (root / 'analysis/results.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) == 2, 'The joint fit commits both points'
    last = float(rows[-1]['fit_result.reduced_chi_square'])
    assert abs(fit.reduced_chi_square - last) > 0.001 * abs(last), (
        'The saved terminal row has rounded the genuinely non-round joint chi-square'
    )
    folder = root / 'analysis/patterns'
    for row in rows:
        key = row['point']
        owned = [folder / f'{bank}-{key}.xye.csv' for bank in ('negative', 'positive')]
        assert all(path.is_file() for path in owned), (
            'Both bank files keep their full data names for the physical committed point'
        )
        for artifact in owned:
            assert len(artifact.read_text().splitlines()) > 1, (
                'Each retained pattern contains actual calculated samples'
            )


def check_colliding_pattern_ownership(root):
    specimen(root, 'mixed-outcome', route='joint-series', alternate=1)
    scan = root / 'experiments/scan'
    (scan / 'negative-01.xye').write_bytes((scan / 'negative-02.xye').read_bytes())
    for name in ('negative', 'positive'):
        for index, suffix in [(1, 'xy'), (2, 'xye')]:
            (scan / f'{name}-{index:02}.xye').rename(scan / f'{name}-point.{suffix}')
    analysis = root / 'analysis/analysis.edi'
    text = (
        analysis
        .read_text()
        .replace('negative-*.xye', 'negative-*')
        .replace('positive-*.xye', 'positive-*')
        .replace('negative-01.xye', 'negative-point.xy')
    )
    analysis.write_text(text)
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    assert project.fit_sequential().patterns_saved == 4, (
        'Both colliding point keys publish their two bank curves'
    )
    folder = root / 'analysis/patterns'
    before = {path.name: path.read_bytes() for path in folder.glob('*.csv')}
    assert set(before) == {
        f'{bank}-point.{extension}.csv'
        for bank in ('negative', 'positive')
        for extension in ('xy', 'xye')
    }, 'The two source extensions give distinct names for each bank'
    reference = {
        name: next(iter(csv.DictReader(contents.decode().splitlines())))
        for name, contents in before.items()
        if name.startswith('positive-')
    }
    assert {float(row['intensity_meas']) for row in reference.values()} == {20.0, 21.0}, (
        'The two reference-bank CSVs have different observations authored for their own points'
    )

    (scan / 'positive-point.xy').unlink()
    resumed = edi.Project.load(root)
    resumed.analysis.sequential_fit.save_patterns = True
    resumed.fit_sequential()
    remaining = {path.name for path in folder.glob('*.csv')}
    assert remaining == {'negative-point.xye.csv', 'positive-point.xye.csv'}, (
        'Only the surviving source names are current after the other companion disappears'
    )
    specimen_csv = folder / 'negative-point.xye.csv'
    with specimen_csv.open(newline='') as stream:
        measured = [float(row['intensity_meas']) for row in csv.DictReader(stream)]
    expected = np.loadtxt(scan / 'negative-point.xye')[:, 1]
    np.testing.assert_allclose(measured, expected, rtol=5e-6, atol=1e-8)
    reference_csv = folder / 'positive-point.xye.csv'
    with reference_csv.open(newline='') as stream:
        assert {float(row['intensity_meas']) for row in csv.DictReader(stream)} == {21.0}, (
            'After the collision the remaining reference CSV still represents the surviving point'
        )
    with (root / 'analysis/results.csv').open(newline='') as stream:
        assert [row['point'] for row in csv.DictReader(stream)] == ['point.xye'], (
            'The surviving source extension also identifies the sole current fitted row'
        )


@contextmanager
def deny_pattern_removal(file):
    if os.name == 'nt':
        with deny_windows_replacement(file):
            with pytest.raises(PermissionError):
                file.unlink()
            yield
        return
    folder = file.parent
    mode = folder.stat().st_mode
    folder.chmod(mode & ~0o222)
    try:
        with pytest.raises(PermissionError):
            file.unlink()
        yield
    finally:
        folder.chmod(mode)


def check_retirement_retries_after_access_returns(root):
    specimen(root, 'mixed-outcome', route='sequential', alternate=0)
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    assert project.fit_sequential().patterns_saved == 2, (
        'The first pass wrote both physical curves before the real deletion fault'
    )
    folder = root / 'analysis/patterns'
    earlier, later = (folder / f'negative-{index:02}.xye.csv' for index in (1, 2))
    unrelated = folder / 'hand-written.csv'
    unrelated.write_bytes(b'owner supplied this file\n')
    legacy = folder / 'negative-02.csv'
    legacy.write_bytes(b'legacy file under the earlier naming rule\n')
    notes = root / 'analysis/scan-notes.csv'
    notes.write_text(
        'file_path,negative_points,skipped_dataset,refusal\n'
        'experiments/scan/negative-02.xye,1,False,\n',
        encoding='utf-8',
    )
    register_pattern_checkpoint(root, (earlier, later, unrelated, legacy))
    before = scan_publication(root)
    assert scan_point_record(root, 'experiments/scan/negative-02.xye') is not None, (
        'Both points completed, so the next run really starts a fresh pass'
    )
    finalized = []
    with deny_pattern_removal(later):
        blocked = edi.Project.load(root)
        blocked.analysis.sequential_fit.save_patterns = False
        problem = pattern_pass_problem(blocked, on_file_complete=finalized.append)
        require_deletion_problem(problem)
        assert 'negative-02' in problem, 'The diagnostic names the denied point or its CSV'
        assert not finalized, 'A refused preflight prevents even the earlier point from running'
        assert scan_publication(root) == before, (
            'A refused fresh pass preserves every prior row, note and pattern byte'
        )

    continuation = root.with_name('continue-retirement')
    shutil.copytree(root, continuation)
    remove_result_point(continuation, 'experiments/scan/negative-01.xye')
    held = scan_point_record(continuation, 'experiments/scan/negative-02.xye')
    register_pattern_checkpoint(
        continuation, (continuation / 'analysis/patterns' / path.name for path in folder.iterdir())
    )
    stop_after_first_point(continuation)
    remaining = scan_publication(continuation)
    assert scan_point_record(continuation, 'experiments/scan/negative-02.xye') == held, (
        'Stopping a continuation retains the row of its unreached point'
    )
    assert remaining['patterns/negative-02.xye.csv'] == before['patterns/negative-02.xye.csv'], (
        'Stopping a continuation retains the same unreached point pattern bytes'
    )
    assert b'negative-02.xye,1,False,' in remaining.get('scan-notes.csv', b''), (
        'A continuation keeps the note of the point it never reached'
    )
    check_unowned_pattern_files(remaining, before)

    stop_after_first_point(root)
    remaining = scan_publication(root)
    assert scan_point_record(root, 'experiments/scan/negative-02.xye') is None, (
        'A stopped fresh pass has no previously written row for its unreached point'
    )
    assert 'patterns/negative-02.xye.csv' not in remaining, (
        'A stopped fresh pass has no previously written file for its unreached point'
    )
    assert b'negative-02.xye' not in remaining.get('scan-notes.csv', b''), (
        'A fresh pass also retires the earlier note with its row and file'
    )
    check_unowned_pattern_files(remaining, before)


def stop_after_first_point(root):
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = False
    completed = []
    result = project.fit_sequential(
        on_file_complete=completed.append, should_cancel=lambda: bool(completed)
    )
    assert result.cancelled, 'The real pass stops after the first completed point'
    assert len(completed) == 1 and completed[0].file_name.endswith('negative-01.xye'), (
        'The stop leaves the second point genuinely unreached'
    )
    assert not (root / 'analysis/patterns/negative-01.xye.csv').exists(), (
        'Refitting with automatic patterns off removes the older curve of the reached point'
    )


def scan_publication(root):
    analysis = root / 'analysis'
    properties = (
        *(analysis / name for name in (*SCAN_LEDGER_FILES, 'scan-notes.csv')),
        *(analysis / 'patterns').glob('*.csv'),
    )
    return {
        path.relative_to(analysis).as_posix(): path.read_bytes()
        for path in properties
        if path.is_file()
    }


def check_unowned_pattern_files(remaining, before):
    for name in ('patterns/hand-written.csv', 'patterns/negative-02.csv'):
        assert remaining.get(name) == before[name], (
            'Unowned and legacy names are outside the current managed outputs'
        )


def scan_point_record(root, point):
    with (root / 'analysis/results.csv').open(newline='') as stream:
        return next(
            (row for row in csv.DictReader(stream) if next(iter(row.values())) == point), None
        )


def pattern_pass_problem(project, **callbacks):
    try:
        return project.fit_sequential(**callbacks).patterns_problem
    except (OSError, RuntimeError, ValueError) as refusal:
        return str(refusal)


def require_deletion_problem(problem):
    assert re.search(r'remov|delet|permission|access|folder|director', problem, re.IGNORECASE), (
        'The caller receives the reason the older pattern could not be retired'
    )


def check_unavailable_patterns_directory(root):
    second = notes_only_scan(root, keep_rows=True)
    project = edi.Project.load(root)
    project.analysis.sequential_fit.save_patterns = True
    folder = root / 'analysis/patterns'
    if os.name == 'posix' and os.geteuid() != 0:
        check_denied_patterns_directory(project, root, folder, second)
        return
    held = folder.with_name('outside-managed-path')
    folder.rename(held)
    folder.write_text('The configured patterns directory is inaccessible.\n')
    earlier = list(held.glob(f'*-{second[-2:]}.*.csv'))
    assert len(earlier) == 2, 'The inaccessible path stands in front of two prior files'
    for file in earlier:
        with pytest.raises((NotADirectoryError, FileNotFoundError)):
            (folder / file.name).stat()
    require_patterns_lookup_problem(project, root, second)
    assert all(file.is_file() for file in earlier), (
        'The displaced files outside the managed patterns path stay intact'
    )


def check_denied_patterns_directory(project, root, folder, second):
    earlier = list(folder.glob(f'*-{second[-2:]}.*.csv'))
    assert len(earlier) == 2, 'The directory starts with both files of the earlier point'
    permissions = folder.stat().st_mode
    contents = {file: file.read_bytes() for file in earlier}
    folder.chmod(0)
    try:
        for file in earlier:
            with pytest.raises(PermissionError):
                file.stat()
        require_patterns_lookup_problem(project, root, second)
    finally:
        folder.chmod(permissions)
    for file, original in contents.items():
        assert file.read_bytes() == original, 'The inaccessible earlier file stays intact'


def require_patterns_lookup_problem(project, root, second):
    before = scan_point_record(root, second)
    assert before is not None, 'The inaccessible pattern has a previously committed fit row'
    problem = pattern_pass_problem(project)
    require_deletion_problem(problem)
    assert scan_point_record(root, second) == before, (
        'An unavailable pattern directory stops replacement of the prior point row'
    )


def check_previous_pass_pattern(root, signed_source, *, obstruction=None, refused_fit=False):
    specimen(root, 'mixed-outcome', route='sequential', alternate=1)
    scan = root / 'experiments/scan'
    first = scan / 'negative-01.xye'
    second_pattern = scan / 'negative-02.xye'
    first.write_bytes(second_pattern.read_bytes())
    project = edi.Project.load(root)
    if refused_fit:
        project.experiments['bank'].excluded_regions = [(75, 82)]
        project.save()
    project.analysis.sequential_fit.save_patterns = True
    good_pass = project.fit_sequential()
    assert good_pass.patterns_saved == 2, 'The earlier pass wrote both physical points'
    earlier = root / 'analysis/patterns/negative-02.xye.csv'
    other = root / 'analysis/patterns/negative-01.xye.csv'
    other_bytes = other.read_bytes()
    assert earlier.stat().st_size > 0, 'The earlier pattern is a real calculated export'
    unrelated = root / 'reports' / earlier.name
    unrelated.parent.mkdir(exist_ok=True)
    original = earlier.read_bytes()
    unrelated.write_bytes(original)
    if obstruction:
        obstruct_pattern_path(earlier, obstruction)
    replace_scan_observations(root, signed_source, refused_fit)
    with (root / 'analysis/results.csv').open() as stream:
        (second,) = [
            next(iter(row.values()))
            for row in csv.DictReader(stream)
            if next(iter(row.values())).endswith(('02', '02.xye'))
        ]
    before = scan_point_record(root, second)
    if not obstruction:
        remove_result_point(root, second)
    replacement = edi.Project.load(root)
    replacement.analysis.sequential_fit.save_patterns = True
    if obstruction:
        original_pass = scan_publication(root)
        require_deletion_problem(pattern_pass_problem(replacement))
        assert (
            scan_publication(root) == original_pass and scan_point_record(root, second) == before
        ), 'Refusing the new pass preserves the earlier rows and files at every point'
    else:
        result = replacement.fit_sequential()
    if refused_fit:
        check_refused_scan_row(root, second)
    elif not obstruction:
        assert second in result.patterns_problem, (
            'The new pass identifies the refused dataset by name'
        )
        assert PHYSICAL_REASON.search(result.patterns_problem), (
            'The refused curve gives its physical cause'
        )
    assert unrelated.read_bytes() == original, (
        'Publication never removes or changes an unrelated file with the same basename'
    )
    if not obstruction:
        assert other.read_bytes() == other_bytes, (
            'Refusing the new second point preserves the retained first point'
        )
    if obstruction:
        assert earlier.is_dir(), 'A same-name folder is never the managed CSV to remove'
        if obstruction == 'nonempty':
            assert (earlier / 'obstruction.txt').is_file(), (
                'Removal never recurses into an obstruction'
            )
    else:
        assert not earlier.exists(), (
            'The canonical current-pass filename cannot deliver an earlier pass after refusal'
        )


def obstruct_pattern_path(path, obstacle):
    path.unlink()
    path.mkdir()
    if obstacle == 'nonempty':
        (path / 'obstruction.txt').write_text('A nonempty directory blocks removal.\n')


def replace_scan_observations(root, signed_source, refused_fit):
    relative = 'experiments/scan/negative-02.xye'
    if refused_fit:
        samples = np.loadtxt(root / relative)
        samples[:, 0] += 20
        assert np.min(samples[:, 0]) > 75, 'The replacement starts inside the exclusion'
        assert np.max(samples[:, 0]) < 82, 'Every replacement observation is excluded'
        np.savetxt(root / relative, samples, fmt='%.12g')
    else:
        (root / relative).write_bytes((signed_source / relative).read_bytes())


def check_refused_scan_row(root, identity):
    with (root / 'analysis/results.csv').open() as stream:
        (row,) = [row for row in csv.DictReader(stream) if next(iter(row.values())) == identity]
    assert row['fit_result.termination'] == 'refused', (
        'The fully masked point records a solver refusal before any fitted curve is available'
    )
    with (root / 'analysis/scan-notes.csv').open() as stream:
        reasons = [
            row['refusal'] for row in csv.DictReader(stream) if identity in row['file_path']
        ]
    assert any('exclu' in reason.lower() for reason in reasons), (
        'The refused result gives the independently arranged exclusion as its cause'
    )


def test_python_reports_fit_completion_and_reopen(tmp_path, capfd):
    root = tmp_path / 'smooth'
    reference = specimen(root, 'smooth')
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        loaded = edi.Project.load(root)
        assert not relevant(observed_messages(capfd, caught)), (
            'The authored starting values do not produce a range warning'
        )
        caught.clear()

        def during_iteration(_event):
            assert not relevant(observed_messages(capfd, caught)), (
                'A trial does not publish an outside coefficient notice'
            )

        result = loaded.fit(on_iteration=during_iteration)
    assert result.success, 'The smooth specimen reaches a successful terminal fit'
    value = coefficient(loaded).value
    assert value < 0, 'The finished fit keeps the independently constructed negative result'
    assert abs(value) <= reference['recovery']['a'], (
        'The fitted coefficient recovers the smooth truth within four errors'
    )
    (line,) = relevant(observed_messages(capfd, caught))
    check_notice(line, value)

    saved = tmp_path / 'saved'
    loaded.save_as(saved)
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        reopened = edi.Project.load(saved)
    assert coefficient(reopened).value == pytest.approx(value, rel=0.03), (
        'Reopening keeps the fitted signed value at saved precision'
    )
    (line,) = relevant(observed_messages(capfd, caught), reopened=True)
    check_notice(line, coefficient(reopened).value, reopened=True)
    check_signed_python(tmp_path / 'signed', tmp_path / 'signed-saved', capfd)
    check_signed_scan(tmp_path / 'signed-scan')
    check_unfitted_signed_project_cif(tmp_path / 'signed-calc')
    check_nexus_keeps_only_the_physical_auxiliary_signal(tmp_path / 'nexus')
    check_new_scan_settings_keep_the_failed_fit(tmp_path / 'fit-then-declare-scan')
    check_bank_export_after_switching_fit_mode(tmp_path / 'bank-scope')
    single = tmp_path / 'named-single'
    specimen(single, 'signed')
    result = edi.Project.load(single).analysis.fit()
    assert result.status == edi.FitStatus.NOT_PHYSICAL
    assert result.where == 'bank', 'The immediate Python Single fit names its owning experiment'
    for mode in ('single', 'joint'):
        check_refused_rounded_save(tmp_path / f'refused-{mode}', mode)


def check_new_scan_settings_keep_the_failed_fit(root):
    specimen(root, 'rounding-hides-line')
    project = edi.Project.load(root)
    assert project.fit().status == edi.FitStatus.NOT_PHYSICAL, (
        'The unrounded ordinary fit really owns the failed physical outcome'
    )
    project.save()
    check_saved_signed_fit(root)
    assert file_coefficient(root) == 0.489998, (
        'Rounding puts the persisted coefficient below the authored Bragg sine'
    )
    source = root.parent / 'scan-settings-source'
    specimen(source, 'signed', route='sequential')
    reopened = edi.Project.load(root)
    assert not reopened.analysis.sequential_fit.data_dir, (
        'The failed record is initially owned by an ordinary fit with no scan'
    )
    shutil.copytree(source / 'experiments/scan', root / 'experiments/scan')
    reopened.analysis.sequential_fit.data_dir = 'experiments/scan'
    assert reopened.analysis.sequential_fit.data_dir, 'The edit actually declares a real scan'
    check_ordinary_fit_export_refusal(reopened)
    reopened.save()
    check_saved_signed_fit(root)
    saved = edi.Project.load(root)
    assert saved.analysis.sequential_fit.data_dir, 'The newly declared scan survives another open'
    check_ordinary_fit_export_refusal(saved)
    check_historical_fit_in_report(saved)
    check_archive_scope_twice(saved, source, check_ordinary_fit_export_refusal)


def check_archive_scope_twice(project, folder, check):
    for generation in (1, 2):
        archived = folder / f'scope-{generation}.zip'
        project.export_zip(archived)
        opened = edi.Project.load(archived)
        restored = folder / f'scope-restored-{generation}'
        opened.save_as(restored)
        project = edi.Project.load(restored)
        check(project)


def check_bank_export_after_switching_fit_mode(folder):
    for fitted_mode, changed_mode in [('joint', 'independent'), ('independent', 'joint')]:
        root = folder / fitted_mode
        specimen(root, 'rounding-hides-line', route='joint')
        project = edi.Project.load(root)
        project.analysis.fitting_mode = fitted_mode
        assert project.fit().status == edi.FitStatus.NOT_PHYSICAL, (
            'The originally selected mode produces a real unsuccessful physical outcome'
        )
        project.save()
        check_saved_signed_fit(root)
        saved = edi.Project.load(root)
        saved.analysis.fitting_mode = changed_mode
        saved.analysis.calculate()
        with pytest.raises((RuntimeError, ValueError), match=PHYSICAL_REASON):
            saved._experiment_csv(0)
        if fitted_mode == 'joint':
            with pytest.raises((RuntimeError, ValueError), match=PHYSICAL_REASON):
                saved._experiment_csv(1)
        else:
            assert 'intensity_calc' in saved._experiment_csv(1), (
                'The other bank stays exportable after switching Independent to Joint'
            )


def check_ordinary_fit_export_refusal(project):
    project.analysis.calculate()
    for handoff in (project._experiment_csv, project._structure_cif_text):
        with pytest.raises((RuntimeError, ValueError), match=PHYSICAL_REASON):
            handoff(0)


def check_refused_rounded_save(root, mode):
    specimen(root, 'rounding-sign', route=mode)
    project = edi.Project.load(root)
    fit = project.fit()
    assert fit.success, 'The first fit of the unrounded curve really succeeds'
    before = (root / 'analysis/analysis.edi').read_bytes()
    occupied = root.parent / f'file-{mode}'
    occupied.write_text('The Save As parent is a regular file.\n')
    with pytest.raises((OSError, RuntimeError, ValueError)):
        project.save_as(occupied / 'cannot-be-created')
    parked = root.with_name(root.name + '-parked')
    root.rename(parked)
    root.write_text('The current Save destination is obstructed.\n')
    try:
        with pytest.raises((OSError, RuntimeError, ValueError)):
            project.save()
    finally:
        root.unlink()
        parked.rename(root)
    assert (root / 'analysis/analysis.edi').read_bytes() == before, (
        'The source analysis retains its original outcome after the saves fail'
    )
    assert coefficient(project).value == pytest.approx(0.4899966, rel=0, abs=1e-14), (
        'A refused save cannot adopt the rounded coefficient'
    )
    destination = root / 'reports/still-live.cif'
    project.report.save_cif(destination)
    (record,) = [
        block
        for block in gemmi.cif.read_file(str(destination))
        if block.find_value('_edi_fit_result.success') is not None
    ]
    assert record.find_value('_edi_fit_result.success') == 'true', (
        'Reporting the held project after failure still shows the successful unrounded fit'
    )


def check_nexus_keeps_only_the_physical_auxiliary_signal(folder):
    for signed in (False, True):
        source = folder / ('signed' if signed else 'ordinary')
        specimen(source, 'signed')
        project = edi.Project.load(source)
        if not signed:
            project.experiments['bank'].surface_roughness.pitschke_a.value = 0
        project.analysis.calculate()
        assert project.experiments['bank'].data.calculated_not_physical is signed
        archive = source.with_suffix('.h5')
        project.save_as(archive)
        objects = h5dump(archive, '-n').decode()
        assert '/entry/bank/intensity_meas' in objects, 'NeXus retains the measured signal'
        assert ('/entry/bank/intensity_calc' in objects) is not signed, (
            'Only the physical NeXus project publishes a calculated auxiliary signal'
        )


def check_unfitted_signed_project_cif(root):
    specimen(root, 'signed')
    project = edi.Project.load(root)
    project.analysis.calculate()
    destination = root / 'reports/signed-calculation.cif'
    problem = None
    try:
        project.report.save_cif(destination)
    except (RuntimeError, ValueError) as refusal:
        problem = str(refusal)
    if problem is not None:
        check_refused_handoff(problem, destination)
        return
    text = destination.read_text()
    calculated = re.search(
        r'^_(?:edi_)?data\.intensity_calc|^_pd_(?:calc|proc)\.intensity_(?:calc|total)',
        text,
        re.MULTILINE,
    )
    if calculated:
        assert PHYSICAL_REASON.search(text), (
            'A project CIF that contains signed calculated samples must qualify them'
        )


def test_cli_reports_fit_completion_and_reopen(tmp_path):
    root = tmp_path / 'smooth'
    reference = specimen(root, 'smooth')

    module = [sys.executable, '-m', 'edi']

    def command(operation, *flags, project=root, prefix=module):
        result = subprocess.run(
            [*prefix, operation, str(project), *flags],
            text=True,
            capture_output=True,
            check=False,
            timeout=30,
        )
        assert result.returncode == 0, f'The CLI {operation} succeeds with the advisory limit'
        return result

    for mode in ('single', 'joint'):
        for label, prefix in [('module', module), ('standalone', standalone_command())]:
            folder = tmp_path / 'rounding' / label / f'rounded-{mode}'
            check_command_save_reports_rounded_status(folder, mode, command, prefix)

    fit = command('fit', '--report', 'machine', '--verbosity', 'full')
    assert 'status=done' in fit.stdout, 'The CLI emits a successful terminal fit record'
    (line,) = relevant(fit.stderr)
    value = file_coefficient(root)
    assert value < 0, 'The CLI saves the negative fitted value'
    assert abs(value) <= reference['recovery']['a'], (
        'The CLI coefficient is within four errors of the smooth specimen truth'
    )
    check_notice(line, value)
    reopened = command('calc', '--dry')
    (line,) = relevant(reopened.stderr, reopened=True)
    check_notice(line, value, reopened=True)

    for label, prefix in [('module', module), ('standalone', standalone_command())]:
        signed = tmp_path / label
        specimen(signed, 'signed')
        fit = command(
            'fit', '--report', 'machine', '--verbosity', 'full', project=signed, prefix=prefix
        )
        assert 'status=not_physical' in fit.stdout, (
            'The Edi CLI reports the physical failure without dropping the fit record'
        )
        assert 'converged=false' in fit.stdout, 'The signed CLI fit does not declare convergence'
        assert 'stopping_rule=negative_surface_roughness' in fit.stdout, (
            'The Edi CLI gives the dedicated signed fit reason'
        )
        check_signed_warning(fit.stderr)
        check_saved_signed_fit(signed)
        # The module's calc command reopens the project written by each fit
        # command. The standalone command has no calc verb.
        reopened = command('calc', '--dry', project=signed, prefix=module)
        check_signed_warning(reopened.stderr)
        human_source = tmp_path / (label + '-human')
        specimen(human_source, 'signed')
        human = command('fit', '--report', 'human', '--dry', project=human_source, prefix=prefix)
        reason = re.search(r'not.physical|negative.surface.roughness', human.stdout, re.IGNORECASE)
        assert reason, f'{label} explains the physical outcome in its human fit summary'

    # Edi's calc command is provided by the module. Crysta's native calc
    # exercises the corresponding standalone handoff in its own suite.
    check_calc_experiment_handoff(tmp_path / 'module-writeback', command, module)
    check_calc_inline_handoff(tmp_path / 'module-inline', command, module)
    for tag in ('_pd_calc.intensity_total', '_pd_calc_intensity_total'):
        check_calc_inline_handoff(tmp_path / tag, command, module, cif_tag=tag)
    check_program_export_keeps_failed_fit_refusal(tmp_path / 'other-program')


def check_calc_experiment_handoff(folder, command, prefix):
    specimen(folder, 'signed')
    bank = folder / 'experiments/bank.edi'
    signed = bank.read_text()
    assert '_data_calc.intensity_calc' not in signed, 'The fixture starts without a written curve'
    bank.write_text(
        signed.replace('_surface_roughness.pitschke_a 0.5', '_surface_roughness.pitschke_a 0')
    )
    command('calc', project=folder, prefix=prefix)
    physical = bank.read_text()
    assert '_data_calc.intensity_calc' in physical, (
        'The same non-dry command writes a physical series to its experiment'
    )
    ordinary = '_surface_roughness.pitschke_a 0\n'
    assert physical.count(ordinary) == 1, 'Only the strength changes before recalculation'
    bank.write_text(physical.replace(ordinary, '_surface_roughness.pitschke_a 0.5\n'))
    check_signed_warning(command('calc', project=folder, prefix=prefix).stderr)
    written = bank.read_text()
    assert '_data.intensity_meas' in written, 'Writing preserves the authored observations'
    assert '_data_calc.intensity_calc' not in written, (
        'The signed calculation omits its series and removes the previous physical samples'
    )


def check_calc_inline_handoff(root, command, prefix, *, cif_tag=None):
    specimen(root, 'signed')
    bank = root / 'experiments/bank.edi'
    bank.write_text(
        bank.read_text().replace(
            '_surface_roughness.pitschke_a 0.5', '_surface_roughness.pitschke_a 0'
        )
    )
    project = edi.Project.load(root)
    project.analysis.calculate()
    project.save()
    old = bank.read_text()
    assert '_data.intensity_calc' in old and '_data_calc.intensity_calc' not in old, (
        'An ordinary Save supplied the inline curve'
    )
    changed, count = re.subn(
        r'(?m)^(_surface_roughness\.pitschke_a[ \t]+)0(?:\.0+)?$', r'\g<1>0.5', old
    )
    assert count == 1, 'The saved file changes only its physical strength before calc'
    if cif_tag is not None:
        cif = bank.with_suffix('.cif')
        bank.rename(cif)
        bank = cif
        changed = changed.replace('_data.intensity_calc', cif_tag)
        fields = gemmi.cif.read_string(changed).sole_block().find_values(cif_tag)
        assert any(value not in {'.', '?'} for value in fields), (
            'The standard CIF calculated column contains a previously published curve'
        )
    bank.write_text(changed)
    check_signed_warning(command('calc', project=root, prefix=prefix).stderr)
    after = bank.read_text()
    if cif_tag is not None:
        fields = gemmi.cif.read_string(after).sole_block().find_values(cif_tag)
        assert all(value in {'.', '?'} for value in fields), (
            'Calc retires every old standard CIF calculated sample when withholding the curve'
        )
    document = gemmi.cif.read_string(after).sole_block()
    assert all(value in {'.', '?'} for value in document.find_values('_data.intensity_calc')), (
        'The inline column has no calculated samples after withholding'
    )
    assert not len(document.find_values('_data_calc.intensity_calc')), (
        'Withholding does not write a replacement calculated series'
    )
    assert saved_measurements(after) == saved_measurements(old), (
        'Withholding preserves the measured cells'
    )


def saved_measurements(text):
    cif = gemmi.cif.read_string(re.sub(r'\[[^\]\n]*\]', lambda match: repr(match[0]), text))
    block = cif.sole_block()
    cells = tuple(
        tuple(block.find_values(tag))
        for tag in ('_data.two_theta', '_data.intensity_meas', '_data.intensity_meas_su')
    )
    assert all(cells), 'The experiment carries its measured grid, observations and sigmas'
    return cells


def check_program_export_keeps_failed_fit_refusal(folder):
    source, control = folder / 'failed', folder / 'ordinary'
    for root in (source, control):
        specimen(root, 'signed')
        project = edi.Project.load(root)
        if root == source:
            assert project.fit().status == edi.FitStatus.NOT_PHYSICAL
        project.experiments['bank'].surface_roughness_type = 'none'
        project.save()
        # The comparison requires a profile that every selected exporter supports.
        bank = root / 'experiments/bank.edi'
        text = bank.read_text()
        assert text.count('_peak_profile.function cwl_gaussian') == 1
        bank.write_text(
            text.replace(
                '_peak_profile.function cwl_gaussian',
                '_peak_profile.function cwl_tch_pseudo_voigt',
            )
        )
    check_saved_signed_fit(source)
    prefix = standalone_command()
    for program in ('fullprof', 'jana', 'cryspy'):
        okay = folder / f'{program}-ordinary'
        refused = folder / f'{program}-refused'
        for root, output in [(control, okay), (source, refused)]:
            run = subprocess.run(
                [*prefix, 'export', program, str(root), str(output), '--fixed'],
                capture_output=True,
                text=True,
                timeout=30,
                check=False,
            )
            if root == control:
                assert run.returncode == 0 and any(output.iterdir()), (
                    f'{program} can publish the ordinary structure: {run.stderr}'
                )
            else:
                assert run.returncode != 0 and PHYSICAL_REASON.search(run.stdout + run.stderr), (
                    f'{program} refuses because the saved fit is nonphysical'
                )
                assert not any(path.is_file() for path in output.rglob('*')), (
                    f'{program} leaves no files usable by the other program'
                )


def check_command_save_reports_rounded_status(crossing, mode, command, prefix):
    reference = specimen(crossing, 'rounding-sign', route=mode)
    dry = command('fit', '--report', 'machine', '--dry', project=crossing, prefix=prefix)
    original = dict(line.split('=', 1) for line in dry.stdout.splitlines() if '=' in line)
    assert original.get('status') == 'done' and original.get('converged') == 'true', (
        'The unrounded command reports a successful fit'
    )
    assert not (crossing / 'analysis/results.csv').exists(), (
        'The dry control did not publish the fit row examined after Save'
    )
    saved = command('fit', '--report', 'machine', project=crossing, prefix=prefix)
    assert re.search(r'negative.*roughness|roughness.*negative', saved.stderr, re.IGNORECASE), (
        'The saving command reports the newly inverted rounded line'
    )
    terminal = dict(line.split('=', 1) for line in saved.stdout.splitlines() if '=' in line)
    assert terminal.get('status') == 'not_physical' and terminal.get('converged') == 'false', (
        'The command reports the unsuccessful physical status of the saved project'
    )
    assert terminal.get('x-edi.status_before_save') == original['status'], (
        'The command identifies its successful solve before rounding'
    )
    assert file_coefficient(crossing) == reference['rounded'], (
        'The saved coefficient crosses the independently placed Bragg sine'
    )
    record = check_saved_signed_fit(crossing)
    assert terminal.get('stopping_rule') == record.find_value('_fit_result.stopping_rule'), (
        'The saving command and the saved record give the same physical stop reason'
    )
    with (crossing / 'analysis/results.csv').open(newline='') as stream:
        (row,) = list(csv.DictReader(stream))
    assert row['fit_result.success'].lower() == record.find_value('_fit_result.success'), (
        'The analysis CSV describes the same unsuccessful saved fit as the project'
    )
    assert row['fit_result.termination'] == terminal['status'], (
        'The analysis CSV gives the physical outcome reported by the command'
    )


@pytest.mark.parametrize('route', ['sequential', 'joint-series'])
@pytest.mark.parametrize('signed_point', [1, 2], ids=['early-signed', 'terminal-signed'])
def test_edi_scan_keeps_point_metrics_separate_from_the_deciding_outcome(
    tmp_path, route, signed_point
):
    root = tmp_path / f'scan-{route}-{signed_point}'
    specimen(root, 'mixed-outcome', route=route, alternate=signed_point)
    project = edi.Project.load(root)
    result, histories = observe_point_histories(project)
    ledger = root / 'analysis/results.csv'
    with ledger.open(newline='') as stream:
        points = {next(iter(row.values())): row for row in csv.DictReader(stream)}
    (early,) = [name for name in points if name.endswith(('01', '01.xye'))]
    (terminal,) = [name for name in points if name.endswith(('02', '02.xye'))]
    deciding = early if signed_point == 1 else terminal
    assert points[deciding]['fit_result.termination'] == 'not_physical', (
        'The independently inverted point really owns the physical failure'
    )
    cli_root = root.with_name(root.name + '-cli-resume')
    stage_scan_gap(root, cli_root, early)
    command = [
        sys.executable,
        '-m',
        'edi',
        'fit',
        str(cli_root),
        '--report',
        'machine',
        '--verbosity',
        'full',
    ]
    resumed = subprocess.run(command, capture_output=True, text=True, timeout=30, check=False)
    assert resumed.returncode == 0, 'Edi fits the actual gap before reporting: ' + resumed.stderr
    with (cli_root / 'analysis/results.csv').open(newline='') as stream:
        retained = {next(iter(row.values())): row for row in csv.DictReader(stream)}
    assert early in retained, 'The machine route actually fills the missing row'
    assert retained[terminal] == points[terminal], 'The retained terminal row is unchanged'
    check_saved_scan_fit(cli_root, deciding, retained[deciding])
    machine = dict(line.split('=', 1) for line in resumed.stdout.splitlines() if '=' in line)
    assert deciding in machine.get('x-crysta.where', ''), (
        'The machine record identifies the named fit that decides the scan'
    )
    deciding_row = retained[deciding]
    assert machine['status'] == 'not_physical', 'The deciding fit is physically unsuccessful'
    check_machine_scan_metrics(machine, deciding_row)
    if deciding == terminal:
        check_retained_history(machine, histories, terminal)
    check_returned_scope(result, points[terminal], points[deciding], deciding, signed_point)

    check_python_resume_and_exports(
        root, tmp_path / 'save-as', early, terminal, points, deciding, signed_point
    )

    if signed_point == 1:
        check_legacy_and_new_scan_factors(tmp_path / f'legacy-{route}', route)
        if route == 'sequential':
            check_series_scopes(tmp_path / 'series')
    if route == 'sequential' and signed_point == 2:
        check_scan_report_without_template(tmp_path / 'historical-report')


def check_scan_report_without_template(root):
    specimen(root, 'mixed-outcome', route='sequential', alternate=2)
    project = edi.Project.load(root)
    assert project.fit_sequential().status == edi.FitStatus.NOT_PHYSICAL, (
        'The authored terminal point installs a historical failed scan fit'
    )
    project.save()
    point = 'negative-02.xye'
    with (root / 'analysis/results.csv').open(newline='') as stream:
        points = {row['file_path']: row for row in csv.DictReader(stream)}
    assert any(path.endswith(point) for path in points), (
        'The retained scan has the actual deciding point before losing its template'
    )
    check_historical_fit_in_report(edi.Project.load(root), point, points)
    remove_result_point(root, 'experiments/scan/negative-01.xye')
    assert (root / 'experiments/scan/negative-01.xye').is_file(), (
        'Only the template fit row is missing, while its declared measurements remain'
    )
    historical = edi.Project.load(root)
    assert historical.analysis.sequential_fit.data_dir, (
        'The missing result row belongs to a still-declared scan'
    )
    check_historical_fit_in_report(historical, point, points)
    remove_scan_settings_from_file(root)
    edited = edi.Project.load(root)
    edited.save()
    reopened = edi.Project.load(root)
    assert not reopened.analysis.sequential_fit.data_dir, (
        'The visible settings no longer declare a scan'
    )
    check_historical_fit_in_report(reopened, point, points)


def remove_scan_settings_from_file(root):
    # The supported file edit removes the declaration as a whole; the
    # Python data-dir setter requires a directory for a declared scan.
    file = root / 'analysis/analysis.edi'
    text = file.read_text()
    edited, count = re.subn(r'(?m)^_sequential_fit\.[^\n]+\n', '', text)
    assert count, 'The fixture actually clears the authored scan declaration'
    edited = re.sub(r'(?m)^_fitting_mode\.type\s+\S+', '_fitting_mode.type single', edited)
    file.write_text(edited)


def check_historical_fit_in_report(project, point=None, points=None):
    html = project.report.as_html(excluded=['charts'])
    embedded = re.search(
        r'<script(?=[^>]*\bid="edi-report-model")(?=[^>]*\btype="application/json")[^>]*>(.*?)</script>',
        html,
        re.DOTALL,
    )
    assert embedded, 'The report contains its reader model'
    fit = next(
        part
        for part in json.loads(embedded[1])['analysis_categories']
        if part['id'] == 'fit_result'
    )
    visible = ' '.join(row['text'] for row in fit['rows'])
    assert PHYSICAL_REASON.search(visible), 'The report keeps the saved failed fit visible'
    if point is None:
        assert 'negative-' not in visible, (
            'Adding scan settings does not give the ordinary fit a point'
        )
    else:
        assert point in visible, (
            'The historical scan failure still names its actual deciding point'
        )
        assert 'negative-01.xye' not in ' '.join(
            row['text'] for row in fit['rows'] if 'decid' in row['label'].lower()
        ), 'The unavailable template cannot take the role of the deciding point'
        check_html_dataset_metrics(fit['rows'], points)


def scan_record(root):
    return gemmi.cif.read_string(
        'data_analysis\n' + (root / 'analysis/analysis.edi').read_text()
    ).sole_block()


def check_legacy_and_new_scan_factors(root, route):
    legacy = specimen(root, 'legacy-factors', route=route)
    project = edi.Project.load(root)
    project.save()
    assert_legacy_qualities(scan_record(root), legacy)
    project.analysis.fitting_mode = 'single'
    moved = root.parent / 'mode-changed'
    project.save_as(moved)
    assert_legacy_qualities(scan_record(moved), legacy)
    if route == 'sequential':
        cleared = edi.Project.load(moved)
        assert cleared.analysis.sequential_fit.data_dir, 'The reopened record was a declared scan'
        remove_scan_settings_from_file(moved)
        cleared = edi.Project.load(moved)
        cleared.analysis.calculate()
        cleared.save()
        assert_legacy_qualities(scan_record(moved), legacy)
        saved = edi.Project.load(moved)
        assert not saved.analysis.sequential_fit.data_dir, (
            'The scan stays cleared after opening again'
        )
        saved.analysis.calculate()
        saved.save()
        assert_legacy_qualities(scan_record(moved), legacy)

        def check_archived_legacy(project):
            assert not project.analysis.sequential_fit.data_dir, 'The archived scan stays cleared'
            project.analysis.calculate()
            project.save()
            assert_legacy_qualities(scan_record(Path(project.location)), legacy)

        check_archive_scope_twice(saved, root.parent, check_archived_legacy)
    fresh = root.parent / 'replacement' / root.name
    specimen(fresh, 'legacy-factors', route=route)
    new = edi.Project.load(fresh)
    new.fit_sequential()
    new.save()
    check_unscoped_factors_are_gone(scan_record(fresh))


def assert_legacy_qualities(record, legacy):
    for tag, expected in legacy.items():
        assert [
            gemmi.cif.as_number(stored) for stored in record.find_values(tag)
        ] == pytest.approx([float(expected)], rel=0, abs=1e-12), (
            f'Save preserves legacy scan field {tag} through a mode change'
        )


def check_unscoped_factors_are_gone(record):
    for tag in (
        '_fit_result.prof_wr_factor',
        '_fit_result_bank.prof_wr_factor',
        '_fit_result_phase.bragg_r_factor',
        '_fit_result_phase.f_r_factor',
    ):
        assert all(value in {'', '.', '?'} for value in record.find_values(tag)), (
            f'Writing a new scan or series record clears prior unscoped field {tag}'
        )


def check_series_scopes(root):
    specimen(root, 'parametric-factors')
    p = edi.Project.load(root)
    series = p.fit_joint_scan()
    p.save()
    record = scan_record(root)
    check_unscoped_factors_are_gone(record)
    assert at_written_precision(
        series.reduced_chi_square, record.find_value('_fit_result.reduced_chi_square')
    ), 'The saved chi-square belongs to the joint series solve'
    assert '01' in (record.find_value('_fit_result.message') or ''), (
        'The series outcome identifies the independently signed first point'
    )
    machine = root.parent / 'machine-series' / root.name
    specimen(machine, 'parametric-factors')
    check_series_parameter_scope(machine)
    assert str(series.values_of).endswith('negative-02.xye'), (
        'Python names the terminal point supplying the whole-series coefficients'
    )
    assert series.rwp is None or not math.isfinite(series.rwp), (
        'The whole-series Python result has no unscoped point Rwp'
    )


def check_series_parameter_scope(root):
    result = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'fit',
            str(root),
            '--dry',
            '--report',
            'machine',
            '--verbosity',
            'full',
        ],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, 'The machine route reports the series outcome'
    fields = dict(line.split('=', 1) for line in result.stdout.splitlines() if '=' in line)
    check_series_machine_values(fields)
    wrong = dict(fields)
    background = series_background_label(fields)
    wrong[background] = '9'
    with pytest.raises(AssertionError, match='authored background of the named terminal point'):
        check_series_machine_values(wrong)


def series_background_label(fields):
    labels = [
        key for key in fields if re.fullmatch(r'param\.(?:bank\.)?background\[0\]\.value', key)
    ]
    assert len(labels) == 1, 'The series reports exactly one indexed background coefficient'
    return labels[0]


def check_series_machine_values(fields):
    deciding = fields.get('x-crysta.where', '')
    assert deciding.endswith('negative-01.xye'), (
        'The series outcome identifies the independently signed first point'
    )
    rwp = fields.get('rwp', '')
    assert rwp in {'', '.', '?'} or not math.isfinite(float(rwp)), (
        'The whole-series machine result has no unscoped point Rwp'
    )
    values_of = fields.get('x-edi.values_of', '')
    assert values_of.endswith('negative-02.xye'), (
        'The series identifies the terminal point supplying its parameter values'
    )
    background = float(fields[series_background_label(fields)])
    assert background == pytest.approx(10, abs=0.005), (
        'The coefficient matches the independently authored background of the named terminal point'
    )


def observe_point_histories(project):
    pending = []
    histories = {}

    def on_iteration(record):
        pending.append((record.iteration, record.rwp, record.reduced_chi_square))

    def on_file(record):
        histories[record.file_name] = tuple(pending)
        pending.clear()

    result = project.fit_sequential(on_iteration=on_iteration, on_file_complete=on_file)
    return result, histories


def check_retained_history(machine, histories, terminal):
    shown = {
        key: value
        for key, value in machine.items()
        if re.fullmatch(r'iter\.[0-9]+\.(rwp|reduced_chi_square)', key)
    }
    if shown:
        expected = {
            f'iter.{iteration}.{metric}': value
            for name, records in histories.items()
            if name == terminal or name.endswith(terminal)
            for iteration, rwp, chi in records
            for metric, value in (('rwp', rwp), ('reduced_chi_square', chi))
        }
        assert shown.keys() == expected.keys(), (
            'History published beside a retained fit has the iteration indices of that point'
        )
        for key, value in shown.items():
            assert at_written_precision(expected[key], value), (
                f'The published {key} comes from its own original callback'
            )


def check_python_resume_and_exports(
    root, destination, early, terminal, points, deciding, signed_point
):
    first = root
    root = first.with_name(first.name + '-python-resume')
    stage_scan_gap(first, root, early)
    resumed_project = edi.Project.load(root)
    python_resume = resumed_project.fit_sequential()
    with (root / 'analysis/results.csv').open(newline='') as stream:
        after_python = {next(iter(row.values())): row for row in csv.DictReader(stream)}
    assert after_python[terminal] == points[terminal], 'Python resume also keeps the terminal row'
    assert early in after_python, 'Python resume fills the actual gap'
    check_returned_scope(
        python_resume, after_python[terminal], after_python[deciding], deciding, signed_point
    )

    resumed_project.save()
    source_files = list((root / 'experiments/scan').glob(f'*-{signed_point:02}.xye'))
    observations = sum(len(file.read_text().splitlines()) for file in source_files)
    assert observations > 0, 'The fixture counts the deciding point in its own measurement files'
    for location in (root, destination):
        if location == destination:
            resumed_project.save_as(destination)
        block = check_saved_scan_fit(location, deciding, after_python[deciding])
        for item, number in (
            ('n_data_points', observations),
            ('degrees_of_freedom', observations - len(source_files)),
        ):
            recorded = block.find_value(f'_fit_result.{item}')
            if recorded not in {None, '0', '.', '?'}:
                assert int(recorded) == number, f'The retained fit owns its saved {item}'
        objective = block.find_value('_fit_result.objective_value')
        if objective not in {None, '.', '?'}:
            dof = block.find_value('_fit_result.degrees_of_freedom')
            assert dof not in {None, '0', '.', '?'}, (
                'The saved record cannot reconstruct the objective of a fit with unknown counts'
            )
            expected = int(dof) * float(after_python[deciding]['fit_result.reduced_chi_square'])
            assert float(objective) == pytest.approx(expected, rel=2e-5), (
                'The stored objective is consistent with agreement and count for the named point'
            )
    reports = edi.Project.load(destination).report
    check_scan_reports(reports, destination, deciding, after_python)


def check_machine_scan_metrics(machine, deciding_row):
    for item, column in (
        ('iterations', 'iterations'),
        ('reduced_chi_square', 'reduced_chi_square'),
        ('rwp', 'r_wp'),
    ):
        value = machine.get(item, 'nan')
        if math.isfinite(float(value)) and (item != 'iterations' or value != '0'):
            assert at_written_precision(value, deciding_row[f'fit_result.{column}']), (
                f'The machine report gives {item} only for the named point'
            )


def check_scan_reports(reports, root, deciding, rows):
    cif = root / 'reports/deciding.cif'
    reports.save_cif(cif)
    (record,) = [
        block
        for block in gemmi.cif.read_file(str(cif))
        if block.find_value('_edi_fit_result.exit_reason')
    ]
    assert record.find_value('_edi_fit_result.exit_reason') == 'not_physical', (
        'The project CIF qualifies the fit result it reports'
    )
    check_published_scan_metrics(record, '_edi_fit_result.', deciding, rows[deciding])
    html = root / 'reports/deciding.html'
    reports.save_html(html, offline=False)
    embedded = re.search(
        r'<script(?=[^>]*\bid="edi-report-model")(?=[^>]*\btype="application/json")[^>]*>(.*?)</script>',
        html.read_text(),
        re.DOTALL,
    )
    assert embedded, 'The HTML carries the published scan report model'
    (fit,) = [
        category
        for category in json.loads(embedded[1])['analysis_categories']
        if category['id'] == 'fit_result'
    ]
    visible = ' '.join(item['text'] for item in fit['rows'])
    assert deciding in visible, 'The HTML identifies the actual deciding scan point'
    assert PHYSICAL_REASON.search(visible), 'The HTML qualifies the named scan fit'
    if deciding.endswith(('02', '02.xye')):
        check_different_report_template(json.loads(embedded[1]), deciding)
    check_html_dataset_metrics(fit['rows'], rows)


def check_html_dataset_metrics(items, rows):
    for item in items:
        label = item['label'].lower().replace(' ', '')
        if label == 'reducedχ²' and re.fullmatch(r'[0-9.]+', item['text']):
            (name,) = [row['text'] for row in items if row['label'] == 'Dataset']
            label_match = re.fullmatch(r'negative-(\d{2})\.xye', name)
            (owner,) = [
                record
                for point, record in rows.items()
                if Path(point).name == name or (label_match and point == label_match[1])
            ]
            assert at_written_precision(owner['fit_result.reduced_chi_square'], item['text']), (
                'The HTML quality belongs to the dataset named separately from overall status'
            )


def check_different_report_template(model, deciding):
    summaries = [
        category
        for category in model['analysis_categories']
        if 'fit' in category['id'] or 'scan' in category['id']
    ]
    rows = [item for category in summaries for item in category['rows']]
    template = re.compile(r'(?:negative-01(?:\.xye)?|(?<!\d)01)(?!\d)')
    assert any(template.search(item['text']) for item in rows), (
        'The report names the first, independently successful template dataset'
    )
    assert any(
        item['label'].lower().strip() == 'overall status' and PHYSICAL_REASON.search(item['text'])
        for item in rows
    ) or any(
        'decid' in item['label'].lower() and PHYSICAL_REASON.search(item['text']) for item in rows
    ), 'The physical failure is identified as the deciding or overall scan outcome'
    assert all(
        item['text'].lower().strip() != 'success'
        for item in rows
        if item['label'].lower().strip() == 'overall status'
    ), 'The successful template row cannot stand in for the failed whole scan'
    assert any(deciding in item['text'] for item in rows), (
        'The report also names the distinct point whose failure decides the scan'
    )


def check_saved_scan_fit(root, deciding, deciding_row):
    record = check_saved_signed_fit(root)
    check_published_scan_metrics(record, '_fit_result.', deciding, deciding_row)
    return record


def check_published_scan_metrics(record, prefix, deciding, deciding_row):
    assert deciding in (record.find_value(prefix + 'message') or ''), (
        'The saved analysis names the same deciding fit as the scan'
    )
    for item, metric in (
        ('iterations', 'iterations'),
        ('reduced_chi_square', 'reduced_chi_square'),
        ('prof_r_factor', 'r_p'),
        ('prof_wr_factor', 'r_wp'),
        ('prof_wr_expected', 'r_exp'),
    ):
        stored = record.find_value(prefix + item)
        written = deciding_row.get(f'fit_result.{metric}')
        if stored not in {None, '', '.', '?'} and (item != 'iterations' or stored != '0'):
            assert written and at_written_precision(stored, written), (
                f'The published {item} belongs to the named deciding fit'
            )


def check_returned_scope(result, terminal_row, deciding_row, deciding, signed_point):
    assert result.success == (terminal_row['fit_result.success'] == 'True'), (
        'Edi Python still describes the last point in its point result fields'
    )
    assert at_written_precision(
        result.reduced_chi_square, terminal_row['fit_result.reduced_chi_square']
    ), 'The result quality describes that same point'
    outcome = getattr(result, 'scan_outcome', None)
    assert outcome is not None, 'Edi Python separately exposes the deciding scan outcome'
    assert deciding in outcome.where, (
        'The Edi Python scan outcome names the independently bad point'
    )
    assert outcome.stopping_rule == 'negative_surface_roughness', (
        'The Edi Python scan outcome carries the physical cause'
    )
    assert outcome.status == edi.FitStatus.NOT_PHYSICAL, (
        'The Edi scan outcome is a full fit result with the same public status as a direct fit'
    )
    for item, metric in (
        ('iterations', 'iterations'),
        ('reduced_chi_square', 'reduced_chi_square'),
        ('rwp', 'r_wp'),
    ):
        value = getattr(outcome, item, None)
        if value is not None and math.isfinite(value) and (item != 'iterations' or value != 0):
            assert at_written_precision(value, deciding_row[f'fit_result.{metric}']), (
                f'The Python deciding result reports only its own {item}'
            )
    coefficient_paths = (
        'experiment.background[constant].intensity',
        'experiments[bank].background[constant].intensity',
    )
    for fit, expected in ((result, 10), (outcome, 8 + signed_point)):
        if fit.values:
            (background,) = [fit.values[name] for name in coefficient_paths if name in fit.values]
            assert background == pytest.approx(expected, abs=0.005), (
                'The returned background belongs to the point named with that fit'
            )
