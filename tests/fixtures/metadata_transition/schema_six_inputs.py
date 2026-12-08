"""Preserve catalogue byte pins across the declared schema-six vocabulary change."""

import argparse
import difflib
import functools
import hashlib
import json
import re
import subprocess
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key

HERE = Path(__file__).parent
ROOT = HERE.parents[2]
RECEIPT = HERE / 'schema-six-inputs.json'

_PHASE_TERMS = {
    b'broad_gauss_size': b'size_gauss',
    b'broad_gauss_strain': b'strain_gauss',
    b'broad_lorentz_size': b'size_lorentz',
    b'broad_lorentz_strain': b'strain_lorentz',
}
_PROFILE_TERMS = {
    b'type': b'_peak_profile.function',
    b'cutoff_fwhm': b'_peak_profile.cutoff_widths',
    b'mixing_eta_0': b'_peak_profile.mixing_eta_0',
    b'mixing_eta_1': b'_peak_profile.mixing_eta_1',
    b'asym_fcj_1': b'_instrument_profile.asym_fcj_sl',
    b'asym_fcj_2': b'_instrument_profile.asym_fcj_dl',
    **{
        b'asym_beba_' + name: b'_instrument_profile.asym_bb_' + name
        for name in (b'a0', b'b0', b'a1', b'b1', b'limit')
    },
}
_INSTRUMENT_TERM = re.compile(
    rb'(?:broad_gauss_(?:[uvw]|sigma_[012])|broad_lorentz_(?:[xyz]|gamma_[012])|'
    rb'rise_alpha_[01]|decay_beta_[01])'
)
_PROFILE_TOKENS = {
    b'cwl-pseudo-voigt-berar-baldinozzi',
    b'cwl-tch-pseudo-voigt',
    b'cwl-tch-pseudo-voigt-fcj',
    b'tof-jorgensen',
    b'tof-jorgensen-von-dreele',
    b'tof-pseudo-voigt',
}
_COSIO_START = 'pd-neut-cwl_cosio-d20_start-1'
_Y2O3 = 'pd-neut-cwl_y2o3_beta-adp'
_BEER = 'pd-neut-tof_ferrite-austenite-beer_joint'
_PROFILE_LINE = re.compile(rb'(?m)^_peak\.(\w+)([ \t]+)([^\r\n]+)\n')
_LINK = re.compile(rb'(?m)^_linked_structure\.structure_id\n_linked_structure\.scale\n(\S+) ')
_PHASE_TAGS = (
    b'_microstructure.structure_id\n_microstructure.size_model\n_microstructure.strain_model\n'
)
_DORMANT_TAGS = _PHASE_TAGS + (
    b'_microstructure.size_mixing\n_microstructure.strain_mixing\n'
    b'_microstructure.size_gauss\n_microstructure.strain_gauss\n'
    b'_microstructure.size_lorentz\n_microstructure.strain_lorentz\n'
)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def replace_once(data, before, after):
    assert data.count(before) == 1, 'The declared schema-six edit must reach one original cell'
    return data.replace(before, after, 1)


def experiment_rewrite(before, case):
    legacy_size = False

    def profile(match):
        nonlocal legacy_size
        field, separator, value = match.groups()
        if field in _PHASE_TERMS:
            assert re.fullmatch(rb'0(?:\.0*)?', value), (
                'Only fixed-zero archived sample scalars can use the dormant phase row'
            )
            legacy_size = True
            return b''
        if field == b'type':
            assert value in _PROFILE_TOKENS, 'The historical input declares a known profile'
            value = value.replace(b'-', b'_')
        tag = _PROFILE_TERMS.get(field)
        if tag is None:
            assert _INSTRUMENT_TERM.fullmatch(field), 'The renamed instrument field is declared'
            tag = b'_instrument_profile.' + field
        return tag + separator + value + b'\n'

    data, versions = re.subn(rb'(?m)^_edi\.schema_version [23]$', b'_edi.schema_version 6', before)
    assert versions == 1, 'The archived experiment upgrades one schema-two or schema-three line'
    data = _PROFILE_LINE.sub(profile, data)
    assert data.count(b'_peak_profile.function ') == 1, (
        'The schema-six experiment retains one canonical profile selector'
    )
    for old, new in _PHASE_TERMS.items():
        data = data.replace(b'_microstructure.' + old + b'\n', b'_microstructure.' + new + b'\n')
    if case == _COSIO_START:
        assert _LINK.findall(before) == [b'cosio'], (
            'The migrated free zero belongs to the original Cosio link'
        )
        data = replace_once(
            data,
            b'_instrument_profile.broad_lorentz_x 0.\n',
            b'_instrument_profile.broad_lorentz_x 0\n',
        )
        data = replace_once(
            data,
            b'_instrument_profile.broad_lorentz_y 0.()\n',
            b'_instrument_profile.broad_lorentz_y 0\n',
        )
        loop = _PHASE_TAGS + b'_microstructure.size_gauss\n_microstructure.size_lorentz\n'
        loop += b'cosio isotropic none 0 0()\n'
    elif legacy_size or case == _Y2O3:
        phases = _LINK.findall(before)
        assert len(phases) == 1, 'The dormant phase row uses the original linked owner'
        loop = _DORMANT_TAGS + b'"' + phases[0] + b'" none none 1 0 0 0 0 0\n'
    else:
        return data
    assert b'_microstructure.structure_id' not in data, (
        'A migrated dormant or zero-start phase row is inserted exactly once'
    )
    return replace_once(data, b'\nloop_\n_data.', b'\nloop_\n' + loop + b'\nloop_\n_data.')


def expected_replacement(name, before):
    case = name.split('/')[3]
    if '/experiments/' in name:
        return experiment_rewrite(before, case)
    if name.endswith('/README.md'):
        data = before.replace(b'_peak.broad_lorentz_y', b'_microstructure.size_lorentz')
        return re.sub(
            rb'_peak\.(broad_gauss_[uvw]|broad_gauss_sigma_[012]|'
            rb'broad_lorentz_gamma_[012]|decay_beta_[01])\b',
            rb'_instrument_profile.\1',
            data,
        )
    if name.endswith('/expected.json'):
        return replace_once(
            before,
            b'"param.microstructure.broad_lorentz_size.value"',
            b'"param.microstructure.size_lorentz.value"',
        )
    if case == _BEER:
        data = replace_once(
            before, b'\n_constraint.expression\n', b'\n_constraint.id\n_constraint.expression\n'
        )
        return replace_once(
            data,
            b'\n"biso_austenite = biso_ferrite"\n',
            b'\nbiso_austenite "biso_austenite = biso_ferrite"',
        )
    return replace_once(before, b'\nd20.cosio.broad_lorentz_size ', b'\nd20.cosio.size_lorentz ')


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text())['files']


def previous_bytes(relative, data, *, require_current=False):
    key = repository_key(relative)
    row = rows().get(key)
    if row is None:
        return data
    actual = digest(data)
    if not require_current and actual == row['before_sha256']:
        return data
    assert actual == row['after_sha256'], (
        f'{key}: the schema-six witness requires the exact merged source bytes'
    )
    before = restore(data, row)
    assert expected_replacement(key, before) == data, (
        f'{key}: the catalogue migration preserves every byte outside the declared schema edits'
    )
    return before


@functools.cache
def by_content():
    paths = {}
    for name, row in rows().items():
        existing = paths.setdefault(row['after_sha256'], name)
        assert rows()[existing]['before_sha256'] == row['before_sha256'], (
            'Identical staged bytes must have the same archived preimage'
        )
    return paths


def previous_content(data):
    name = by_content().get(digest(data))
    return previous_bytes(name, data) if name is not None else data


def git(*args):
    return subprocess.check_output(['git', '-C', str(ROOT), *args])


def generate(before_ref, after_ref):
    retained = ROOT / 'tests/fixtures/example_catalogue/retained-projects.json'
    inventory = {
        f'docs/user/cli/{record["id"]}/{name}'
        for record in json.loads(retained.read_text())['projects']
        if record['id'] != 'pd-xray-cwl_latp_scan-4f'
        for name in record['sha256']
    }
    changed = git('diff', '--name-only', before_ref, after_ref, '--', 'docs/user/cli').decode()
    files = {}
    for name in sorted(inventory.intersection(changed.splitlines())):
        previous = git('show', f'{before_ref}:{name}')
        current = git('show', f'{after_ref}:{name}')
        assert expected_replacement(name, previous) == current, (
            f'{name}: the merged file must differ only by a declared schema-six edit'
        )
        old = previous.decode().splitlines(keepends=True)
        new = current.decode().splitlines(keepends=True)
        spans = [
            [lo, hi, ''.join(old[old_lo:old_hi])]
            for kind, lo, hi, old_lo, old_hi in difflib.SequenceMatcher(
                None, new, old, autojunk=False
            ).get_opcodes()
            if kind != 'equal'
        ]
        files[name] = {
            'before_sha256': digest(previous),
            'after_sha256': digest(current),
            'spans': spans,
        }
    assert files, 'The catalogue transition must reach a nonempty retained inventory'
    return {
        'commits': [git('rev-parse', ref).decode().strip() for ref in (before_ref, after_ref)],
        'files': files,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before')
    parser.add_argument('after')
    args = parser.parse_args()
    RECEIPT.write_text(json.dumps(generate(args.before, args.after), indent=2) + '\n')


if __name__ == '__main__':
    main()
