"""Preserve catalogue byte pins across the declared schema-six vocabulary change."""

import argparse
import difflib
import functools
import hashlib
import json
import re
import subprocess
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.metadata_transition import (
    descent_sources,
    example_comments,
    example_starts,
    latp_scan,
    microstructure_inputs,
    scan_links,
    yap_padding,
)
from tests.fixtures.path_keys import repository_key

HERE = Path(__file__).parent
ROOT = HERE.parents[2]
RECEIPT = HERE / 'schema-six-inputs.json'
PEAK_WIDTH_RECEIPT = HERE / 'peak-width-inputs.json'
ROUGHNESS_RECEIPT = HERE / 'surface-roughness-inputs.json'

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
    rb'rise_alpha_[01]|decay_beta_[01]|storage_kappa)'
)
_PROFILE_TOKENS = {
    b'cwl-pseudo-voigt-berar-baldinozzi',
    b'cwl-tch-pseudo-voigt',
    b'cwl-tch-pseudo-voigt-fcj',
    b'tof-ikeda-carpenter',
    b'tof-jorgensen',
    b'tof-jorgensen-von-dreele',
    b'tof-pseudo-voigt',
}
_COSIO_START = 'pd-neut-cwl_cosio-d20_start-1'
_CERIA_STANDARD = 'pd-xray-cwl_ceo2-round-robin'
_CERIA_SAMPLE = 'pd-xray-cwl_ceo2-round-robin_sample'
_CERIA_INPUTS = (
    f'docs/user/cli/{_CERIA_STANDARD}/project/analysis/analysis.edi',
    f'docs/user/cli/{_CERIA_STANDARD}/project/experiments/standard.edi',
    f'docs/user/cli/{_CERIA_STANDARD}/project/structures/annealed.edi',
    f'docs/user/cli/{_CERIA_SAMPLE}/project/experiments/sample.edi',
)
_CERIA_RETAKE_REVISIONS = ('da6f282c9', '6037d0439')
_APP_LIF = 'app/examples/pd-xray-cwl_lif/project/experiments/cu_ka.edi'
_APP_LIF_REVISIONS = ('91d3ed43ac543d14b1ffd9fbf2263a7db12830cc', 'b6fbf15fe')
_DORMANT_CW = {'pd-neut-cwl_y2o3_beta-adp', 'pd-neut-cwl_y2o3-spodi'}
_BEER = 'pd-neut-tof_ferrite-austenite-beer_joint'
_ANALYSIS_FINAL_NEWLINE = {
    'pd-neut-cwl_cosio-d20',
    'pd-neut-cwl_cosio-d20_2k',
    'pd-neut-cwl_lbco-hrpt',
    'pd-neut-cwl_lbco-hrpt_le-bail',
    'pd-neut-cwl_lmo-echidna',
    'pd-neut-tof_ferrite-austenite-beer',
    'pd-xray-cwl_lam7o3-p021',
}
_PROFILE_LINE = re.compile(rb'(?m)^_peak\.(\w+)([ \t]+)([^\r\n]+)\n')
_LINK = re.compile(
    rb'(?m)^_linked_structure\.structure_id\n(?:_linked_structure\.\w+\n)+'
    rb'([^\n]+(?:\n[^_\s][^\n]*)*)'
)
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
    phase_terms = {}

    def profile_tag(field):
        tag = _PROFILE_TERMS.get(field)
        if tag is None:
            assert _INSTRUMENT_TERM.fullmatch(field), 'The renamed instrument field is declared'
            tag = b'_instrument_profile.' + field
        return tag

    def profile(match):
        nonlocal legacy_size
        field, separator, value = match.groups()
        if field in _PHASE_TERMS:
            if case == _CERIA_SAMPLE:
                phase_terms[_PHASE_TERMS[field]] = value
                return b''
            assert re.fullmatch(rb'0(?:\.0*)?', value), (
                'Only fixed-zero archived sample scalars can use the dormant phase row'
            )
            legacy_size = True
            return b''
        if field == b'type':
            assert value in _PROFILE_TOKENS, 'The historical input declares a known profile'
            value = value.replace(b'-', b'_')
        return profile_tag(field) + separator + value + b'\n'

    data, versions = re.subn(rb'(?m)^_edi\.schema_version [23]$', b'_edi.schema_version 6', before)
    assert versions == 1, 'The archived experiment upgrades one schema-two or schema-three line'
    data = _PROFILE_LINE.sub(profile, data)
    assert data.count(b'_peak_profile.function ') == 1, (
        'The schema-six experiment retains one canonical profile selector'
    )
    for old, new in _PHASE_TERMS.items():
        data = data.replace(b'_microstructure.' + old + b'\n', b'_microstructure.' + new + b'\n')
    if case == _CERIA_SAMPLE:
        (links,) = _LINK.findall(before)
        (link,) = links.splitlines()
        phase = link.split()[0]
        assert phase == b'broadened', 'The migrated sample widths belong to the linked Ceria phase'
        assert phase_terms[b'strain_gauss'] == phase_terms[b'strain_lorentz'] == b'0', (
            'The legacy Ceria sample fixes the two strain terms at zero'
        )
        data = re.sub(
            rb'(?m)^"_peak\.(\w+)"',
            lambda match: b'"' + profile_tag(match[1]) + b'"',
            data,
        )
        loop = (
            b'loop_\n'
            + _PHASE_TAGS
            + b'_microstructure.size_gauss\n_microstructure.size_lorentz\n'
            + b' '.join((
                phase,
                b'isotropic',
                b'none',
                phase_terms[b'size_gauss'],
                phase_terms[b'size_lorentz'],
            ))
            + b'\n\n'
        )
        return replace_once(
            data,
            b'\n_instrument_profile.broad_gauss_u ',
            b'\n' + loop + b'_instrument_profile.broad_gauss_u ',
        )
    if case == _APP_LIF:
        assert data.endswith(b'_linked_structure.scale\nlif 0.01\n'), (
            'The archived app example has one final link for the original LiF phase'
        )
        data = replace_once(
            data,
            b'_instrument_profile.broad_lorentz_y 0.049268\n',
            b'_instrument_profile.broad_lorentz_y 0\n',
        )
        return (
            data
            + b'\nloop_\n'
            + _PHASE_TAGS
            + b'_microstructure.size_gauss\n_microstructure.size_lorentz\n'
            + b'lif isotropic none 0 0.049268\n'
        )
    if case == _COSIO_START:
        assert _LINK.findall(before)[0].split()[0] == b'cosio', (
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
    elif legacy_size or case in _DORMANT_CW:
        links = _LINK.findall(before)
        assert len(links) == 1, 'The dormant phase rows come from the original link loop'
        phases = [line.split()[0].strip(b'"') for line in links[0].splitlines()]
        assert len(phases) == len(set(phases)), 'The original links must have distinct phase IDs'
        loop = _DORMANT_TAGS + b''.join(
            b'"' + phase + b'" none none 1 0 0 0 0 0\n' for phase in phases
        )
    else:
        return data
    assert b'_microstructure.structure_id' not in data, (
        'A migrated dormant or zero-start phase row is inserted exactly once'
    )
    return replace_once(data, b'\nloop_\n_data.', b'\nloop_\n' + loop + b'\nloop_\n_data.')


def expected_replacement(name, before):
    if name == _APP_LIF:
        return experiment_rewrite(before, _APP_LIF)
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
    return analysis_rewrite(name, case, before)


def analysis_rewrite(name, case, before):
    if case == _BEER:
        data = replace_once(
            before, b'\n_constraint.expression\n', b'\n_constraint.id\n_constraint.expression\n'
        )
        return replace_once(
            data,
            b'\n"biso_austenite = biso_ferrite"\n',
            b'\nbiso_austenite "biso_austenite = biso_ferrite"',
        )
    if '/analysis/' in name:
        data = before
        if case in {'pd-neut-cwl_cosio-d20_2k', 'pd-neut-cwl_cosio-d20_parametric'}:
            data = re.sub(
                rb'(?<=\.)peak\.(asym_fcj_[12]|broad_gauss_[uvw])(?=[ \t\r\n]|$)',
                lambda match: (
                    b'instrument_profile.'
                    + {
                        b'asym_fcj_1': b'asym_fcj_sl',
                        b'asym_fcj_2': b'asym_fcj_dl',
                    }.get(match[1], match[1])
                ),
                data,
            )
        if case in _ANALYSIS_FINAL_NEWLINE:
            assert data.endswith(b'\n') and not data.endswith(b'\n\n'), (
                'The archived analysis has exactly one final newline to remove'
            )
            return data[:-1]
        if case == 'pd-neut-cwl_cosio-d20_parametric':
            return data
    return replace_once(before, b'\nd20.cosio.broad_lorentz_size ', b'\nd20.cosio.size_lorentz ')


@functools.cache
def receipt():
    return json.loads(RECEIPT.read_text())


def rows():
    return receipt()['files']


@functools.cache
def peak_width_rows():
    return json.loads(PEAK_WIDTH_RECEIPT.read_text())['files']


def previous_peak_width_bytes(relative, data):
    """Rewind an exact Combined-width catalogue edit before checking older source pins."""
    row = peak_width_rows().get(repository_key(relative))
    if row is not None and digest(data) == row['after_sha256']:
        return microstructure_inputs.restore(data, row)
    return data


def roughness_edit(name, data):
    """The one edit of the CeO2 sample example: two coefficients and both B iso become free."""
    if '/experiments/' in name:
        # A surface roughness is saved in format 7.
        data = replace_once(data, b'\n_edi.schema_version 6\n', b'\n_edi.schema_version 7\n')
        anchor = b'\n_absorption.type none\n'
        return replace_once(
            data,
            anchor,
            anchor
            + b'\n_surface_roughness.type pitschke\n'
            + b'_surface_roughness.pitschke_a 0()\n_surface_roughness.pitschke_b 0()\n',
        )
    for site in (b'\nCe Ce 0 0 0 a 4 1 0.3', b'\nO O 0.25 0.25 0.25 c 8 1 0.6'):
        data = replace_once(data, site + b' Biso\n', site + b'() Biso\n')
    return data


@functools.cache
def roughness_rows():
    return json.loads(ROUGHNESS_RECEIPT.read_text())['files']


def previous_roughness_bytes(name, data):
    """Rewind the CeO2 sample's exact roughness edit before any older receipt."""
    row = roughness_rows().get(repository_key(name))
    if row is None or digest(data) != row['after_sha256']:
        return data
    before = microstructure_inputs.restore(data, row)
    assert roughness_edit(name, before) == data, (
        f'{name}: only the declared roughness, free B iso and format may differ from before'
    )
    return before


def previous_bytes(relative, data, *, require_current=False):
    key = repository_key(relative)
    data = example_comments.previous_content(data)
    if key == yap_padding.EXPERIMENT:
        data = yap_padding.previous_bytes(data)
    data = previous_roughness_bytes(key, data)
    data = previous_peak_width_bytes(key, example_starts.previous_bytes(key, data))
    previous = latp_scan.previous_bytes(key, data)
    if previous != data:
        assert previous == scan_links.previous_bytes(key, data), (
            'The archived observations and the held LATP template restore the same source bytes'
        )
    data = previous
    row = rows().get(key)
    joined = joined_ceria().get(key)
    if joined and digest(data) == joined['after_sha256']:
        # The two CeO2 examples became one with its own start; the archive holds the earlier one.
        data = microstructure_inputs.restore(data, joined)
    if key in _CERIA_INPUTS:
        retake = receipt()['ceria_calibration_retake']['files'][key]
        if digest(data) == retake['after_sha256']:
            assert row is None or retake['before_sha256'] == row['after_sha256'], (
                'The Ceria calibration retake must lead back to the exact schema-six witness'
            )
            data = microstructure_inputs.restore(data, retake)
    if row is None:
        return data
    actual = digest(data)
    earlier = microstructure_inputs.rows().get(key, {}).get('before_sha256')
    if not require_current and actual in {row['before_sha256'], earlier}:
        return data
    assert actual == row['after_sha256'], (
        f'{key}: the schema-six witness requires the exact merged source bytes'
    )
    before = microstructure_inputs.restore(data, row)
    assert expected_replacement(key, before) == data, (
        f'{key}: the catalogue migration preserves every byte outside the declared schema edits'
    )
    return before


@functools.cache
def joined_ceria():
    receipt = Path(__file__).with_name('joined-ceria-inputs.json')
    return json.loads(receipt.read_text(encoding='utf-8'))['files']


def previous_profile_bytes(name, data):
    """Rewind complete source changes before reading any older metadata receipt."""
    data = previous_peak_width_bytes(name, example_starts.previous_bytes(name, data))
    data = descent_sources.previous_bytes(name, data)
    return microstructure_inputs.previous_bytes(name, previous_bytes(name, data))


@functools.cache
def by_content():
    paths = {}
    for name, row in rows().items():
        existing = paths.setdefault(row['after_sha256'], name)
        assert rows()[existing]['before_sha256'] == row['before_sha256'], (
            'Identical staged bytes must have the same archived preimage'
        )
    return paths


@functools.cache
def peak_width_content():
    return {row['after_sha256']: row for row in peak_width_rows().values()}


def previous_content(data):
    data = yap_padding.previous_bytes(data)
    data = example_starts.previous_content(data)
    changed = peak_width_content().get(digest(data))
    if changed is not None:
        data = microstructure_inputs.restore(data, changed)
    data = descent_sources.previous_content(data)
    if scan_links.previous_content(data) != data:
        return previous_bytes(latp_scan.EXPERIMENT, data)
    name = by_content().get(digest(data))
    return previous_bytes(name, data) if name is not None else data


def git(*args):
    return subprocess.check_output(['git', '-C', str(ROOT), *args])


def source_pair(name, before_ref, after_ref):
    previous = git('show', f'{before_ref}:{name}')
    current = git('show', f'{after_ref}:{name}')
    assert expected_replacement(name, previous) == current, (
        f'{name}: the merged file must differ only by a declared schema-six edit'
    )
    return reverse_spans(previous, current)


def reverse_spans(previous, current):
    old = previous.decode().splitlines(keepends=True)
    new = current.decode().splitlines(keepends=True)
    spans = [
        [lo, hi, ''.join(old[old_lo:old_hi])]
        for kind, lo, hi, old_lo, old_hi in difflib.SequenceMatcher(
            None, new, old, autojunk=False
        ).get_opcodes()
        if kind != 'equal'
    ]
    return {'before_sha256': digest(previous), 'after_sha256': digest(current), 'spans': spans}


def ceria_calibration_retake():
    # The merged two-stage calibration also incorporates the removal of the file lock.
    revisions = [git('rev-parse', rev).decode().strip() for rev in _CERIA_RETAKE_REVISIONS]
    files = {
        name: reverse_spans(*(git('show', f'{rev}:{name}') for rev in revisions))
        for name in _CERIA_INPUTS
    }
    return {'commits': revisions, 'files': files}


def generate(before_ref, after_ref):
    retained = ROOT / 'tests/fixtures/example_catalogue/retained-projects.json'
    inventory = {
        f'docs/user/cli/{record["id"]}/{name}'
        for record in json.loads(retained.read_text())['projects']
        if record['id'] != 'pd-xray-cwl_latp_scan-4f'
        for name in record['sha256']
    }
    source_rows = json.loads((HERE / 'sources.json').read_text())['files']
    inventory.update(source_rows)
    changed = git(
        'diff', '--diff-filter=M', '--name-only', before_ref, after_ref, '--', 'docs/user/cli'
    ).decode()
    for name in changed.splitlines():
        if name.endswith('/project/analysis/analysis.edi') or any(
            name.startswith(f'docs/user/cli/{case}/project/')
            for case in (
                'pd-neut-cwl_cosio-d20_parametric',
                'pd-neut-cwl_lbco-hrpt',
                'pd-neut-tof_ncaf-wish',
            )
        ):
            inventory.add(name)
    # The App oracles preserve the original input pins for these shipped experiments.
    oracle_cases = (
        'pd-neut-cwl_cosio-d20_2k',
        'pd-neut-cwl_cosio-d20_scan-213f',
        'pd-neut-cwl_lbco-hrpt_le-bail',
        'pd-neut-cwl_nio-d20_synthetic',
        'pd-neut-tof_ho2bacuo5-wish',
        'pd-neut-tof_si-sepd_ikeda-carpenter',
        'pd-neut-tof_ncaf-wish-5bank_scan-6p',
        'pd-neut-tof_ncaf-wish-5bank_synthetic-100p',
        'pd-xray-cwl_pbso4-lab_pawley',
        _CERIA_STANDARD,
        _CERIA_SAMPLE,
    )
    inventory.update(
        name
        for name in changed.splitlines()
        if any(
            name.startswith(f'docs/user/cli/{case}/project/experiments/') for case in oracle_cases
        )
    )
    files = {
        name: source_pair(name, before_ref, after_ref)
        for name in sorted(inventory.intersection(changed.splitlines()))
    }
    assert files, 'The catalogue transition must reach a nonempty retained inventory'
    return {
        'commits': [git('rev-parse', ref).decode().strip() for ref in (before_ref, after_ref)],
        'app_example_commits': [
            git('rev-parse', ref).decode().strip() for ref in _APP_LIF_REVISIONS
        ],
        'files': {_APP_LIF: source_pair(_APP_LIF, *_APP_LIF_REVISIONS), **files},
        'ceria_calibration_retake': ceria_calibration_retake(),
    }


def peak_width_transition(before, after):
    """Record the exact preimages of the shipped Combined example changes."""
    paths = git('diff', '--name-only', before, after).decode().splitlines()
    files = {}
    for name in paths:
        previous, current = (git('show', f'{rev}:{name}') for rev in (before, after))
        files[name] = reverse_spans(previous, current)
        path = ROOT / name
        if path != experiment_blocks.packed_experiment(path.parent.parent):
            continue
        old_banks, new_banks = map(experiment_blocks.unpack, (previous, current))
        assert old_banks.keys() == new_banks.keys(), (
            'The Combined transition preserves the exact packed bank identities'
        )
        for bank in old_banks:
            old, new = (
                experiment_blocks.historical_bank_bytes(blocks[bank], path.stem)
                for blocks in (old_banks, new_banks)
            )
            if old != new:
                files[str(Path(name).with_name(bank + '.edi'))] = reverse_spans(old, new)
    return {
        'commits': [git('rev-parse', ref).decode().strip() for ref in (before, after)],
        'files': files,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before')
    parser.add_argument('after')
    parser.add_argument('--peak-width', action='store_true')
    args = parser.parse_args()
    if args.peak_width:
        data = peak_width_transition(args.before, args.after)
        PEAK_WIDTH_RECEIPT.write_text(json.dumps(data, indent=2) + '\n')
    else:
        RECEIPT.write_text(json.dumps(generate(args.before, args.after), indent=2) + '\n')


if __name__ == '__main__':
    main()
