"""Hill-Howard fractions from unequal scales, cell masses and volumes."""

import math
import re
from decimal import Decimal

import edi as engine
import numpy as np
import pytest

from tests.fixtures.multiphase import support as case
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes
from tests.fixtures.report_units.iucr_reference import rounded_pair
from tests.fixtures.weight_fractions.single_phase_bytes import COLUMN, historical_single_fraction


def weighted_project(path, *, free_scales=True):
    case.write_project(path)
    beta = path / 'structures/beta.edi'
    beta.write_text(beta.read_text() + 'Y a Gd Biso 0.23 0.31 0.47 0.35 0.8\n', newline='\n')
    project = engine.Project.load(path)
    rows = case.links(project.experiments[0])
    for name, uncertainty in (('alpha', 0.03), ('beta', 0.012)):
        rows[name].scale.free = free_scales
        if free_scales:
            rows[name].scale.uncertainty = uncertainty
    return project


def expected(scales):
    cell_masses = (0.7, 1.05)
    q = [
        math.prod(case.LENGTHS[name]) * mass
        for name, mass in zip(('alpha', 'beta'), cell_masses, strict=True)
    ]
    denominator = sum(s * mass_volume for s, mass_volume in zip(scales, q, strict=True))
    fractions = [s * mass_volume / denominator for s, mass_volume in zip(scales, q, strict=True)]
    error = q[0] * q[1] * math.hypot(scales[1] * 0.03, scales[0] * 0.012) / denominator**2
    return fractions, error


def fractions(project):
    project.analysis.calculate()
    rows = case.links(project.experiments[0])
    for name in ('alpha', 'beta'):
        assert hasattr(rows[name], 'weight_fraction'), (
            'Linked structures must expose the Hill-Howard weight fraction with its uncertainty'
        )
    return [rows[name].weight_fraction for name in ('alpha', 'beta')]


def test_hill_howard_values_uncertainties_and_warm_scale_changes(tmp_path):
    project = weighted_project(tmp_path / 'input')
    rows = case.links(project.experiments[0])
    for scales in ((2.75, 0.375), (1.125, 0.875), (2.75, 0.375)):
        for name, scale in zip(('alpha', 'beta'), scales, strict=True):
            rows[name].scale.value = scale
        wanted, error = expected(scales)
        actual = fractions(project)
        np.testing.assert_allclose(
            [item.value for item in actual],
            wanted,
            rtol=2e-12,
            atol=1e-14,
            err_msg='Weight fractions must include scale, occupied cell mass and unit-cell volume',
        )
        np.testing.assert_allclose(
            [item.uncertainty for item in actual],
            [error, error],
            rtol=2e-10,
            atol=1e-14,
            err_msg='Weight-fraction uncertainties must propagate scales through normalization',
        )
        assert sum(item.value for item in actual) == pytest.approx(1.0, abs=1e-14), (
            'Calculated phase weight fractions must sum to unity'
        )


def check_saved_fraction(token, wanted):
    match = re.fullmatch(r'([-+\d.]+)\(([1-9]\d)\)', token)
    assert match, 'Each free-scale fraction must save its s.u. as two significant bracket digits'
    value, uncertainty = match.groups()
    sigma = Decimal(uncertainty) * Decimal(10) ** Decimal(value).as_tuple().exponent
    decoded = float(value), float(sigma)
    assert all(math.isfinite(number) for number in decoded), (
        'A saved derived value and its propagated uncertainty must be finite'
    )
    assert decoded[1] > 0, 'A saved nonzero propagated uncertainty must be positive'
    assert decoded == wanted, (
        'The saved fraction and standard uncertainty must match independent two-digit rounding'
    )


def saved_fraction_tokens(saved):
    text = '\n'.join(p.read_text() for p in (saved / 'experiments').glob('*.edi'))
    assert '_linked_structure.weight_fraction' in text, (
        'Saved experiment must carry the derived linked-structure weight fraction'
    )
    lines = text.splitlines()
    index = lines.index('_linked_structure.weight_fraction')
    headers = []
    start = index
    while start and lines[start - 1].startswith('_linked_structure.'):
        start -= 1
    while start < len(lines) and lines[start].startswith('_linked_structure.'):
        headers.append(lines[start])
        start += 1
    column = headers.index('_linked_structure.weight_fraction')
    rows = [line.split() for line in lines[start:] if line.strip()][:2]
    assert len(rows) == 2, 'Saved weight fractions must cover both linked structures'
    return [row[column] for row in rows]


def has_two_digit_uncertainty(value, bracket):
    if re.fullmatch(r'[1-9][0-9]', bracket):
        return True
    if re.fullmatch(r'[1-9][0-9]0+', bracket):
        # Integer brackets can have place zeros, as in 54900(1300).
        _, digits, exponent = Decimal(value).as_tuple()
        zeros = len(bracket) - 2 - exponent
        return exponent >= 0 and (zeros <= 0 or not any(digits[-zeros:]))
    if re.fullmatch(r'[1-9][0-9]0*\.', bracket):
        # A terminal decimal point makes a whole-number uncertainty explicit.
        return True
    if re.fullmatch(r'[0-9]*\.[0-9]+', bracket):
        return len(bracket.replace('.', '').lstrip('0')) == 2
    return False


def check_file_uncertainties(saved):
    number = r'[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?'
    su_token = re.compile(
        rf'(?<!\S)(?P<quote>["\']?)(?P<value>{number})\((?P<su>{number})\)(?P=quote)(?!\S)'
    )
    for path in saved.rglob('*.edi'):
        for token in su_token.finditer(path.read_text(encoding='utf-8')):
            assert not token['quote'], f'CIF numeric tokens stay bare in {path.name}'
            assert token['su'] == '0' or has_two_digit_uncertainty(token['value'], token['su']), (
                f'Every nonzero numeric uncertainty has two significant digits in {path.name}'
            )


def check_saved_profile_and_file_uncertainties(saved):
    profile = (saved / 'experiments/pattern.edi').read_text(encoding='utf-8')
    width = re.search(r'^_instrument_profile\.broad_gauss_u[ \t]+(\S+)$', profile, re.MULTILINE)
    assert width, 'The saved experiment contains the Gaussian U entry in the instrument profile'
    assert width.group(1) == '0.02295(47)', (
        'Gaussian U and its uncertainty use the same two-digit upward rounding as the other fields'
    )
    for tag, token in (
        ('sample_form', 'powder'),
        ('radiation_probe', 'neutron'),
        ('scattering_type', 'bragg'),
    ):
        assert re.search(
            rf'^_experiment_type\.{tag}[ \t]+{token}[ \t]*$', profile, re.MULTILINE
        ), f'CIF saves the ordinary {tag} value without quotes'
    assert re.search(
        r'^_experiment_type\.beam_mode[ \t]+(["\'])constant wavelength\1[ \t]*$',
        profile,
        re.MULTILINE,
    ), 'CIF quotes the beam mode containing a space'
    check_file_uncertainties(saved)


def check_exact_cell_uncertainty(tmp_path):
    nominal, uncertainty = 179.99, 3.04
    rounded_value, rounded_uncertainty = rounded_pair(nominal, uncertainty, 'iucr_99')
    assert 0 < nominal < 180 and rounded_value == 180.0, (
        'Ordinary two-digit rounding would push the authored cell to a degenerate angle'
    )
    project = weighted_project(tmp_path / 'boundary-input')
    gamma = project.structures['alpha'].cell.angle_gamma
    gamma.value = nominal
    gamma.free = True
    gamma.uncertainty = uncertainty
    saved = tmp_path / 'boundary-saved'
    project.save_as(saved)
    text = (saved / 'structures/alpha.edi').read_text(encoding='utf-8')
    assert re.search(r'^_cell\.angle_gamma[ \t]+179\.99\(3\.1\)[ \t]*$', text, re.MULTILINE), (
        'The exact-value save keeps gamma 179.99 and writes the two-digit absolute uncertainty 3.1'
    )
    check_file_uncertainties(saved)
    restored = engine.Project.load(saved)
    gamma = restored.structures['alpha'].cell.angle_gamma
    assert gamma.value == nominal and gamma.uncertainty == rounded_uncertainty and gamma.free, (
        'Reopening preserves the exact angle, the rounded uncertainty and the free flag'
    )


@pytest.mark.parametrize('free_scales', [False, True])
def test_derived_weight_fraction_and_su_are_written_to_edi(tmp_path, free_scales):
    project = weighted_project(tmp_path / 'input', free_scales=free_scales)
    if free_scales:
        # Published in the owner report from the saved two-phase fit.
        width = project.experiments[0].instrument_profile.broad_gauss_u
        width.value = 0.022945859438303476
        width.free = True
        width.uncertainty = 0.00046516481974984695
    before = [(item.value, item.uncertainty) for item in fractions(project)]
    saved = tmp_path / 'saved'
    project.save_as(saved)
    tokens = saved_fraction_tokens(saved)
    if free_scales:
        check_saved_profile_and_file_uncertainties(saved)
        check_exact_cell_uncertainty(tmp_path)
        wanted_fractions, propagated = expected((2.75, 0.375))
        for token, fraction in zip(tokens, wanted_fractions, strict=True):
            wanted = rounded_pair(fraction, propagated, 'iucr_99')
            check_saved_fraction(token, wanted)
            # Exercise missing, zero, truncated and wrong-convention s.u. channels on
            # the actual writer's token; reopening recomputes this dependent quantity.
            value, sigma = token.split('(', 1)
            wrong_digits = '98' if sigma == '99)' else '99'
            for changed in (value, value + '(0)', value + '(nan)', value + f'({wrong_digits})'):
                with pytest.raises(AssertionError):
                    check_saved_fraction(changed, wanted)
    else:
        assert all(re.fullmatch(r'[-+\d.eE]+', token) for token in tokens), (
            'Fractions built only from fixed scales must save bare derived values'
        )
        assert all(error is None or error == 0 for _value, error in before), (
            'Fractions built only from fixed scales must have no uncertainty in memory'
        )
    restored = engine.Project.load(saved)
    after = [(item.value, item.uncertainty) for item in fractions(restored)]
    np.testing.assert_allclose(
        [value for value, _error in after],
        [value for value, _error in before],
        rtol=5e-5,
        atol=1e-9,
        err_msg='Reopened derived fractions must retain their values from the persisted scales',
    )
    if free_scales:
        np.testing.assert_allclose(
            [error for _value, error in after],
            [error for _value, error in before],
            rtol=5e-5,
            atol=1e-9,
            err_msg='Reopened free-scale fractions must recompute their nonzero uncertainties',
        )
    else:
        assert all(error is None or error == 0 for _value, error in after), (
            'Reopened fractions built only from fixed scales must have no uncertainty'
        )


def fraction_column(saved):
    text = (saved / 'experiments/pattern.edi').read_text()
    match = re.search(r'_linked_structure\.weight_fraction\n((?:[^\n]+\n)+)', text)
    assert match, 'Both linked structures keep their saved weight-fraction column'
    return [line.split()[-1] for line in match[1].splitlines()]


@pytest.mark.parametrize('older', [False, True], ids=['no-result', 'older-result'])
@pytest.mark.parametrize('rho', [0.625, -0.375])
def test_stored_cross_scale_correlation_matches_closed_form_quotient(tmp_path, rho, older):
    source = tmp_path / 'input'
    project = weighted_project(source)
    project.save_as(tmp_path / 'seed')
    analysis = tmp_path / 'seed/analysis/analysis.edi'
    # A fit result without the list of what it varied, as every release before the list saved it.
    analysis.write_text(
        analysis.read_text().rstrip()
        + '\n\n_fit_result.result_kind deterministic\n_fit_result.success true' * older
        + f"""

loop_
_fit_parameter_correlation.id
_fit_parameter_correlation.source_kind
_fit_parameter_correlation.parameter_unique_name_i
_fit_parameter_correlation.parameter_unique_name_j
_fit_parameter_correlation.correlation
cross deterministic pattern.linked_structure.alpha.scale pattern.linked_structure.beta.scale {rho}
""",
        newline='\n',
    )
    project = engine.Project.load(tmp_path / 'seed')
    scales = (2.75, 0.375)
    q = (math.prod(case.LENGTHS['alpha']) * 0.7, math.prod(case.LENGTHS['beta']) * 1.05)
    denominator = sum(s * z for s, z in zip(scales, q, strict=True))
    gradient = (
        q[0] * q[1] * scales[1] / denominator**2,
        -q[0] * q[1] * scales[0] / denominator**2,
    )
    # ADR-0092 writes two significant figures. Reload uses that stored
    # coefficient in the quotient rather than the original fit precision.
    written_rho = {0.625: '0.63', -0.375: '-0.38'}[rho]
    uncorrelated = expected(scales)[1]
    for stage, coefficient in (('memory', rho), ('reopened', float(written_rho))):
        variance = (
            (gradient[0] * 0.03) ** 2
            + (gradient[1] * 0.012) ** 2
            + 2 * gradient[0] * gradient[1] * coefficient * 0.03 * 0.012
        )
        wanted = math.sqrt(variance)
        assert not math.isclose(wanted, uncorrelated, rel_tol=0.05), (
            'The independently authored covariance must distinguish omission of the cross term'
        )
        actual = fractions(project)
        np.testing.assert_allclose(
            [item.uncertainty for item in actual],
            [wanted, wanted],
            rtol=5e-5,
            atol=1e-12,
            err_msg='Stored scale correlation must propagate with signed quotient gradients',
        )
        if stage == 'memory':
            saved = tmp_path / 'correlated'
            project.save_as(saved)
            # The s.u. of the formula above, 0.0062394 and 0.0087974, rounded up to two digits.
            assert (
                fraction_column(saved)
                == {
                    0.625: ['0.6236(63)', '0.3764(63)'],
                    -0.375: ['0.6236(88)', '0.3764(88)'],
                }[rho]
            ), 'Save writes each fraction with the uncertainty of the stored correlation'
            text = (saved / 'analysis/analysis.edi').read_text()
            assert '_fit_parameter_correlation.correlation' in text, (
                'Saving a correlated derived result must retain the correlation loop'
            )
            stored_rows = [
                row.split()
                for row in text.splitlines()
                if row.split()[:2] == ['cross', 'deterministic']
            ]
            assert stored_rows == [
                [
                    'cross',
                    'deterministic',
                    'pattern.linked_structure.alpha.scale',
                    'pattern.linked_structure.beta.scale',
                    written_rho,
                ]
            ], 'Saving must retain the named nonzero cross-scale correlation at ADR-0092 precision'
            project = engine.Project.load(saved)

    check_correlation_omission(saved, written_rho, wanted, uncorrelated)


def check_correlation_omission(saved, rho, wanted, uncorrelated):
    path = saved / 'analysis/analysis.edi'
    text = path.read_text()
    row = (
        r'(?m)^(cross\s+deterministic\s+pattern\.linked_structure\.alpha\.scale\s+'
        r'pattern\.linked_structure\.beta\.scale\s+)' + re.escape(str(rho)) + r'(?=\s|$)'
    )
    changed, count = re.subn(row, r'\g<1>0', text)
    assert count == 1, 'The covariance escape must zero the actual stored cross-scale coefficient'
    path.write_text(changed, newline='\n')
    zeroed = fractions(engine.Project.load(saved))
    np.testing.assert_allclose(
        [item.uncertainty for item in zeroed],
        [uncorrelated, uncorrelated],
        rtol=5e-5,
        atol=1e-12,
        err_msg='An absent cross covariance must recover the independent scale-error formula',
    )
    with pytest.raises(AssertionError, match='stored covariance escape'):
        np.testing.assert_allclose(
            [item.uncertainty for item in zeroed],
            [wanted, wanted],
            rtol=5e-5,
            atol=1e-12,
            err_msg='stored covariance escape',
        )


@pytest.mark.parametrize('state', ['single', 'one-disabled', 'all-disabled'])
@pytest.mark.parametrize('free_scale', [False, True])
def test_single_enabled_fraction_is_unity_in_memory_save_and_reopen(tmp_path, state, free_scale):
    source = tmp_path / 'input'
    phases = ('alpha',) if state == 'single' else ('alpha', 'beta')
    case.write_project(source, phases=phases)
    project = engine.Project.load(source)
    experiment = project.experiments[0]
    rows = case.links(experiment)
    if state in {'one-disabled', 'all-disabled'}:
        case.enable(rows['beta'], value=False)
    if state == 'all-disabled':
        case.enable(rows['alpha'], value=False)
    for name in tuple(rows.keys()):
        row = rows[name]
        disabled = state == 'all-disabled' or (state == 'one-disabled' and name == 'beta')
        if free_scale and disabled:
            with pytest.raises(
                ValueError, match=re.escape("this fit's data cannot determine it")
            ) as error:
                row.scale.free = True
            assert f'linked_structure.{name}.scale' in str(error.value), (
                'A disabled-link free refusal names its scale and the missing data reason'
            )
            assert not row.scale.free, 'A refused disabled-link scale stays fixed'
        else:
            row.scale.free = free_scale
        if free_scale:
            row.scale.uncertainty = 0.03
    for stage in ('first', 'reopened'):
        rows = case.links(project.experiments[0])
        for name in tuple(rows.keys()):
            row = rows[name]
            disabled = state == 'all-disabled' or (state == 'one-disabled' and name == 'beta')
            assert row.scale.free == (free_scale and not disabled), (
                'Only enabled-link scales retain their free choice in memory and after reload'
            )
            fraction = row.weight_fraction
            if state == 'all-disabled' or name == 'beta':
                assert fraction is None, 'Disabled links retain no share in memory or after reload'
            else:
                assert fraction is not None, 'A sole enabled link exposes its derived fraction'
                assert fraction.value.hex() == (1.0).hex(), (
                    'A sole enabled linked structure has exactly unity weight fraction'
                )
                assert fraction.uncertainty is None, (
                    'A sole enabled fraction has no uncertainty even with a free uncertain scale'
                )
        destination = tmp_path / stage
        project.save_as(destination)
        data = native_edi_bytes((destination / 'experiments/pattern.edi').read_bytes())
        legacy = historical_single_fraction('experiments/pattern.edi', data)
        assert COLUMN not in legacy, 'The historical byte view retains the pre-column schema'
        assert COLUMN in data, 'Every saved linked experiment gains the fraction column'
        project = engine.Project.load(destination)


@pytest.mark.parametrize('damage', ['missing', 'wrong', 'uncertainty', 'duplicate', 'disabled'])
def test_unity_byte_adaptation_refuses_changed_or_missing_fraction(damage):
    before = (
        b'data_pattern\nloop_\n_linked_structure.structure_id\n'
        b'_linked_structure.scale\n_linked_structure.enabled\n'
        b'alpha 2.75 true\nbeta 0.375 false\n\n'
    )
    after = before.replace(b'alpha 2.75 true', COLUMN + b'alpha 2.75 true 1.0').replace(
        b'beta 0.375 false', b'beta 0.375 false .'
    )
    assert historical_single_fraction('experiments/pattern.edi', after) == before, (
        'Before: absent column; after: checked unity/dot cells preserve every other byte'
    )
    changed = {
        'missing': before,
        'wrong': after.replace(b'1.0', b'0.9'),
        'uncertainty': after.replace(b'1.0', b'1.0(0)'),
        'duplicate': after.replace(COLUMN, COLUMN * 2),
        'disabled': after.replace(b'false .', b'false 1.0'),
    }[damage]
    with pytest.raises(AssertionError):
        historical_single_fraction('experiments/pattern.edi', changed)
    different = after.replace(b'2.75', b'2.76')
    assert historical_single_fraction('experiments/pattern.edi', different) != before, (
        'The fraction adaptation retains unrelated scale changes for the exact old byte oracle'
    )
    assert historical_single_fraction('structures/pattern.edi', after) == after, (
        'The fraction adaptation never removes similarly spelled structure bytes'
    )


def test_three_enabled_fractions_keep_hill_howard_normalization_and_saved_values(tmp_path):
    source = tmp_path / 'input'
    case.write_project(source)
    gamma = source / 'structures/gamma.edi'
    gamma.write_text(
        (source / 'structures/alpha.edi').read_text().replace('data_alpha', 'data_gamma'),
        newline='\n',
    )
    path = source / 'experiments/pattern.edi'
    path.write_text(
        path.read_text().replace('beta 0.375\n', 'beta 0.375\ngamma 1.25\n'), newline='\n'
    )
    project = engine.Project.load(source)
    amounts = [
        2.75 * math.prod(case.LENGTHS['alpha']),
        0.375 * math.prod(case.LENGTHS['beta']),
        1.25 * math.prod(case.LENGTHS['alpha']),
    ]
    wanted = [amount / sum(amounts) for amount in amounts]
    rows = case.links(project.experiments[0])
    np.testing.assert_allclose(
        [rows[name].weight_fraction.value for name in ('alpha', 'beta', 'gamma')],
        wanted,
        rtol=2e-12,
        atol=1e-14,
        err_msg='Three enabled structures retain normalized scale times cell mass times volume',
    )
    project.save_as(tmp_path / 'saved')
    data = native_edi_bytes((tmp_path / 'saved/experiments/pattern.edi').read_bytes())
    assert historical_single_fraction('experiments/pattern.edi', data) == data, (
        'The single-structure adaptation leaves every byte of a multiphase saved experiment intact'
    )
    match = re.search(rb'_linked_structure.weight_fraction\n((?:[^\n]+\n)+)', data)
    assert match, 'Three linked structures retain their saved weight-fraction column'
    np.testing.assert_allclose(
        [float(line.split()[-1]) for line in match[1].splitlines()],
        wanted,
        rtol=2e-12,
        atol=1e-14,
        err_msg='Every multiphase saved fraction retains its independently normalized value',
    )


def test_fraction_after_a_scan_has_no_uncertainty_beside_an_undetermined_scale(tmp_path):
    source = tmp_path / 'input'
    case.write_project(source)
    beta = source / 'structures/beta.edi'
    beta.write_text(beta.read_text() + 'Y a Gd Biso 0.23 0.31 0.47 0.35 0.8\n', newline='\n')
    # Bragg's law puts alpha's (001) at 20.6 degrees. The nearest reflections of beta, at 19.3 and
    # 24.8 degrees, are further away than five widths of 0.1: these points say nothing about it.
    counts = (10, 40, 95, 140, 100, 35, 12, 2)
    points = ''.join(f'{20.3 + 0.1 * i:.1f} {count} 1\n' for i, count in enumerate(counts))
    pattern = source / 'experiments/pattern.edi'
    head, marker, _ = pattern.read_text().partition('_data.intensity_meas_su\n')
    head = head.replace('alpha 2.75\n', 'alpha 2.750(30)\n').replace(
        'beta 0.375\n', 'beta 0.375()\n'
    )
    assert '2.750(30)' in head, 'The scale of alpha is free and has an s.u.'
    assert '0.375()' in head, 'The scale of beta is free and has no s.u.'
    pattern.write_text(head + marker + points, newline='\n')
    (source / 'scan').mkdir()
    (source / 'scan/one.xy').write_text(points, newline='\n')
    settings = source / 'analysis/analysis.edi'
    settings.write_text(
        settings.read_text()
        + '_fitting_mode.type sequential\n_sequential_fit.data_dir scan\n'
        + '_sequential_fit.file_pattern *.xy\n_sequential_fit.template_file one.xy\n',
        newline='\n',
    )
    project = engine.Project.load(source)
    result = project.analysis.fit()
    [undetermined] = [name for name, su in result.uncertainty.items() if math.isnan(su)]
    assert len(result.uncertainty) == 2, 'The last point fitted both scales'
    assert 'beta' in undetermined, 'The last point leaves the scale of beta undetermined'
    saved = tmp_path / 'saved'
    project.save_as(saved)
    for stage, scanned in (('after the scan', project), ('reopened', engine.Project.load(saved))):
        assert all(
            item.uncertainty is None or math.isnan(item.uncertainty) for item in fractions(scanned)
        ), f'A fraction states no s.u. while one of its scales has an unknown one, {stage}'
    assert not any('(' in token for token in fraction_column(saved)), (
        'The saved fractions carry no s.u. that leaves the undetermined scale out'
    )
