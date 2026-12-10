"""Reconstruct legacy TCH regression bytes after checking the relocated phase width."""

import math
import re

_PROFILE = re.compile(rb'(?m)^_peak\.type cwl-tch-pseudo-voigt(?:-fcj)?$')
_PHASE = re.compile(rb'(?m)^loop_\n((?:_microstructure\.\w+\n)+)([^\n]+)\n(?=\n|\Z)')
_LINK = re.compile(
    rb'(?m)^loop_\n_linked_structure\.structure_id\n'
    rb'(?:_linked_structure\.\w+\n)+([^\n]+)\n(?=\n|\Z)'
)
_REFLECTIONS = re.compile(rb'(?m)^loop_\n((?:_refln\.\w+\n)+)((?:[0-9][^\n]*\n)+)')


def numeric(token):
    return float(token.split(b'(', 1)[0])


def pure_lorentzian_report(size, strain, wavelength):
    """Derive Balzar's reported breadth quantities from the archived Lorentzian widths."""
    wanted = {}
    if size > 0:
        area = 18 * wavelength / (math.pi**2 * size)
        wanted.update({b'_refln.size_lvol': 2 * area, b'_refln.size_larea': area})
    if strain > 0:
        wanted[b'_refln.strain'] = 250000 * math.pi**2 * strain / 360
    return wanted


def reflection_columns(match, phase, size, strain, wavelength):
    """Check Balzar's pure-Lorentzian breadth quantities at saved precision."""
    wanted = pure_lorentzian_report(size, strain, wavelength)
    names = match[1].splitlines()
    derived = {b'_refln.size_lvol', b'_refln.size_larea', b'_refln.strain'}
    assert [name for name in names if name in derived] == list(wanted), (
        'The legacy pure Lorentzian width publishes every expected reflection quantity in order'
    )
    if not wanted:
        return match[0]
    assert names[-len(wanted) :] == list(wanted), (
        'The new quantities follow every surviving historical reflection column'
    )
    structure_index = names.index(b'_refln.structure_id')
    payload = []
    for line in match[2].splitlines():
        retained, *reported = line.rsplit(b' ', len(wanted))
        assert retained.split()[structure_index] == phase, (
            'Each migrated reflection quantity belongs to the single linked phase'
        )
        assert all(
            math.isclose(numeric(token), value, rel_tol=1e-5)
            for token, value in zip(reported, wanted.values(), strict=True)
        ), 'Each reported size or strain retains the independently calculated Lorentzian breadth'
        payload.append(retained)
    return b'loop_\n' + b'\n'.join([*names[: -len(wanted)], *payload]) + b'\n'


def phase_term(row, family):
    gauss = row.pop(b'broad_gauss_' + family, None)
    lorentz = row.pop(b'broad_lorentz_' + family, None)
    model = row.pop(family + b'_model')
    present = lorentz is not None
    assert (model, gauss) == ((b'isotropic', b'0') if present else (b'none', None)), (
        'A migrated legacy Lorentzian term retains its isotropic model and fixed zero Gaussian'
    )
    return lorentz


def restore_legacy_cw_widths(data):
    """Invert only the single-phase scalar-to-row move and retain historical width bytes."""
    phase_loop = _PHASE.search(data)
    link = _LINK.search(data)
    if not (_PROFILE.search(data) and phase_loop and link):
        return data
    labels = [tag.removeprefix(b'_microstructure.') for tag in phase_loop[1].splitlines()]
    expected_order = [
        b'structure_id',
        b'size_model',
        b'strain_model',
        b'broad_gauss_size',
        b'broad_gauss_strain',
        b'broad_lorentz_size',
        b'broad_lorentz_strain',
    ]
    assert labels == [name for name in expected_order if name in labels], (
        'The migrated row writes each present field once in canonical order'
    )
    row = dict(zip(labels, phase_loop[2].split(), strict=True))
    phase = row.pop(b'structure_id')
    assert phase == link[1].split()[0], 'The migrated widths retain the historic linked structure'
    size = phase_term(row, b'size')
    strain = phase_term(row, b'strain')
    assert not row, 'The migrated row has no fields beyond the archived widths and their models'
    assert size is not None or strain is not None, (
        'The migrated phase names an active archived width'
    )
    for term, value in ((b'y', size), (b'x', strain)):
        if value is None:
            continue
        tag = b'_peak.broad_lorentz_' + term
        pattern = rb'(?m)^(' + re.escape(tag) + rb' )0$'
        data, count = re.subn(pattern, lambda match, value=value: match[1] + value, data)
        assert count == 1, 'The evacuated instrument coefficient stays fixed at exactly zero'
    wavelength = re.search(rb'(?m)^_instrument\.setup_wavelength (\S+)$', data)
    assert wavelength, 'A saved CW width has the wavelength needed for the breadth calculation'
    data = data.replace(b'\n' + phase_loop[0], b'', 1)
    return _REFLECTIONS.sub(
        lambda match: reflection_columns(
            match, phase, numeric(size or b'0'), numeric(strain or b'0'), numeric(wavelength[1])
        ),
        data,
    )


def restore_legacy_cw_fit_start(data):
    """Return the archived Cosio fit-start width to its previous coordinate and order."""
    moved = re.findall(rb'(?m)^d20\.cosio\.size_lorentz ([^\n]+\n)', data)
    if not moved:
        return data
    assert len(moved) == 1, 'The archived Cosio fit start has exactly one relocated size'
    anchor = rb'(?m)^d20\.calib_twotheta_offset '
    assert len(re.findall(anchor, data)) == 1, (
        'The archived Cosio fit start has exactly one offset anchor before the phase cells'
    )
    remaining = data.replace(b'd20.cosio.size_lorentz ' + moved[0], b'', 1)
    return re.sub(anchor, lambda match: b'd20.broad_lorentz_y ' + moved[0] + match[0], remaining)
