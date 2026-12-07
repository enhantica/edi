"""Invert the published profile spelling change before comparing historical byte pins."""

import re

_RENAMED_INSTRUMENT = {
    'asym_fcj_sl': 'asym_fcj_1',
    'asym_fcj_dl': 'asym_fcj_2',
    'kind': 'resolution_kind',
    'broad_gauss_law': 'gauss_law',
    'broad_lorentz_law': 'lorentz_law',
    **{f'asym_bb_{name}': f'asym_beba_{name}' for name in ('a0', 'a1', 'b0', 'b1', 'limit')},
    **{
        f'{law}_time_{group}_{index}': f'{law}_{group}_{index}'
        for law in ('rise', 'decay')
        for group in ('epithermal', 'thermal')
        for index in (0, 1)
    },
}
_RENAMED_PROFILE = {'function': 'type', 'cutoff_widths': 'cutoff_fwhm'}
_RENAMED_MICROSTRUCTURE = {
    'size_gauss': 'broad_gauss_size',
    'size_lorentz': 'broad_lorentz_size',
    'strain_gauss': 'broad_gauss_strain',
    'strain_lorentz': 'broad_lorentz_strain',
    'size_axial_form': 'axial_form',
    'size_ellipsoid_form': 'ellipsoid_basis',
    **{f'size_index_{axis}': f'axis_{axis}' for axis in 'hkl'},
}
_PROFILE = re.compile(
    rb'(?m)^(_(?:peak_profile|instrument_profile|instrument_profile_table)\.)(\w+)'
)
_MICRO = re.compile(rb'(?m)^(_microstructure\.)(\w+)')
_FIT_FUNCTION = re.compile(rb'(?m)^(_(?:peak\.type|fit_result\.profile_function)\s+)([a-z_]+)')
_EXPERIMENT_SCHEMA = re.compile(rb'(?m)^(_edi\.schema_version[ \t]+)6$')

_PROFILE_BLOCKS = re.compile(
    rb'(?m)^((?:_peak_profile\.[^\n]+\n)+)\n((?:_instrument_profile\.[^\n]+\n)+)'
)


def _merged_peak_block(match):
    """Use the old serial order of the two categories with their original payloads."""
    selection = match[1].splitlines(keepends=True)
    instrument = match[2].splitlines(keepends=True)
    mixing = [line for line in selection if line.startswith(b'_peak_profile.mixing_')]
    cutoff = [line for line in selection if line.startswith(b'_peak_profile.cutoff_widths ')]
    function = [line for line in selection if line.startswith(b'_peak_profile.function ')]
    law_prefixes = (
        b'_instrument_profile.broad_gauss_law ',
        b'_instrument_profile.broad_lorentz_law ',
        b'_instrument_profile.kind ',
    )
    laws = [line for line in instrument if line.startswith(law_prefixes)]
    coefficients = [line for line in instrument if not line.startswith(law_prefixes)]
    if len(selection) != len(function) + len(cutoff) + len(mixing):
        return match[0]
    asymmetry = next(
        (
            i
            for i, line in enumerate(coefficients)
            if line.startswith(b'_instrument_profile.asym_')
        ),
        len(coefficients),
    )
    return b''.join([
        *coefficients[:asymmetry],
        *mixing,
        *coefficients[asymmetry:],
        *cutoff,
        *laws,
        *function,
    ])


def profile_schema_five(data):
    """Project only the names. The calling gate still checks all historical bytes."""
    if not _EXPERIMENT_SCHEMA.search(data):
        return data
    assert not re.search(rb'(?m)^_(?:peak|peak_table)\.', data), (
        'A schema-six save must use current profile categories before restoring old byte names'
    )

    def profile(match):
        category, tag = match.groups()
        if category == b'_instrument_profile_table.':
            return b'_peak_table.' + tag
        aliases = _RENAMED_PROFILE if category == b'_peak_profile.' else _RENAMED_INSTRUMENT
        return b'_peak.' + aliases.get(tag.decode(), tag.decode()).encode()

    data = _PROFILE.sub(profile, _PROFILE_BLOCKS.sub(_merged_peak_block, data))
    data = _MICRO.sub(
        lambda m: m[1] + _RENAMED_MICROSTRUCTURE.get(m[2].decode(), m[2].decode()).encode(),
        data,
    )
    data = re.sub(
        rb'(?m)^(_microstructure_(?:size|strain)_coefficient\.)basis_label\b', rb'\1label', data
    )
    data = _FIT_FUNCTION.sub(lambda m: m[1] + m[2].replace(b'_', b'-'), data)
    data = re.sub(rb'(?m)^(_peak\.(?:gauss|lorentz)_law\s+)tan_theta\b', rb'\1tan', data)
    return _EXPERIMENT_SCHEMA.sub(rb'\g<1>5', data)
