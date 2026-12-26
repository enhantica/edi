"""Recover the earlier receipt bytes for historical source comparisons."""

import functools
import hashlib
import json
from pathlib import Path

from tests.fixtures.metadata_transition import example_constraints, model_limit_pins
from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key

RECEIPT = Path(__file__).with_suffix('.json')
BASE = '9c405aa0c7c3161731ecd774845d5e04d685c6fd'
LAB6_PIN = 'docs/user/cli/pd-neut-cwl_lab6-11b-echidna_tch-fcj/expected.json'
LAB6_COMBINED = 'e63f02ec7bed3620361a50f3790166f4f4eb63f6'
COSIO_PIN = 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/expected.json'
FAST_DESCENT = '07fb53050971ff368de780ec22a602903ed90b0f'
COSIO_APERTURE = '0aa068769d4e275e999bca39cf0db103f516e624'
CERIA_PIN = 'docs/user/cli/pd-xray-cwl_ceo2-round-robin/expected.json'


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text(encoding='utf-8'))['files']


def previous_bytes(name, data):
    data = example_constraints.previous_content(data)
    data = model_limit_pins.previous_bytes(repository_key(name), data)
    row = rows().get(repository_key(name))
    if row is not None:
        for key in ('gaussian_width', 'lorentzian_width', 'fcj_aperture', 'combined_width'):
            retake = row.get(key)
            if retake is not None and hashlib.sha256(data).hexdigest() == retake['after_sha256']:
                data = restore(data, retake)
        if hashlib.sha256(data).hexdigest() == row['after_sha256']:
            return restore(data, row)
    return data


def generate(*, only=None):
    from tests.fixtures.example_catalogue.capture_retained_stops import (  # noqa: PLC0415
        require_pin_values_only,
    )
    from tests.fixtures.metadata_transition.schema_six_inputs import (  # noqa: PLC0415
        ROOT,
        git,
        reverse_spans,
    )

    if only is None:
        files = {}
        names = (
            git('diff', '--name-only', BASE, '--', 'docs/user/cli/**/expected.json')
            .decode()
            .splitlines()
        )
    else:
        files = dict(rows())
        names = [only]
    for name in names:
        before = git('show', f'{BASE}:{name}')
        after = (ROOT / name).read_bytes()
        followup = {}
        if name == LAB6_PIN:
            separate, combined = (
                git('show', f'{rev}:{name}') for rev in (LAB6_COMBINED + '^', LAB6_COMBINED)
            )
            previous_key = b'"param.microstructure.size_lorentz.value"'
            current_key = b'"param.broad_lorentz_y.value"'
            assert separate.count(previous_key) == 1 and combined == separate.replace(
                previous_key, current_key
            ), 'The LaB6 width change retains every FullProf value, tolerance and other byte'
            assert after == combined, 'The LaB6 receipt binds the entire Combined-width pin'
            followup['combined_width'] = reverse_spans(separate, combined)
            after = separate
        elif name == COSIO_PIN:
            aperture = git('show', f'{COSIO_APERTURE}:{name}')
            current = json.loads(after)
            rerun = current['source'].pop('lorentzian_width')
            assert rerun['kind'] == 'fit-rerun' and '51499520254' in rerun['reason'], (
                'The CoSiO peak-width receipt must identify the authorized fit rerun'
            )
            require_pin_values_only(json.loads(aperture), current)
            followup['lorentzian_width'] = reverse_spans(aperture, after)
            after = aperture
            fast_descent = git('show', f'{FAST_DESCENT}:{name}')
            current = json.loads(after)
            rerun = current['source'].pop('fcj_aperture')
            assert rerun['kind'] == 'fit-rerun' and '49634110328' in rerun['reason'], (
                'The CoSiO aperture receipt must identify the authorized fit rerun'
            )
            require_pin_values_only(json.loads(fast_descent), current)
            followup['fcj_aperture'] = reverse_spans(fast_descent, after)
            after = fast_descent
        elif name == CERIA_PIN:
            fast_descent = git('show', f'{FAST_DESCENT}:{name}')
            current = json.loads(after)
            rerun = current['source'].pop('gaussian_width')
            assert rerun['kind'] == 'fit-rerun' and '51547859995' in rerun['reason'], (
                'The ceria peak-width receipt must identify the authorized fit rerun'
            )
            require_pin_values_only(json.loads(fast_descent), current)
            followup['gaussian_width'] = reverse_spans(fast_descent, after)
            after = fast_descent
        new = json.loads(after)
        provenance = new['source'].pop('fast_descent')
        assert provenance['engine'] == 'edi (fast descent regression pins)', (
            'Only the declared fast descent rerun may replace a receipt'
        )
        require_pin_values_only(json.loads(before), new)
        files[name] = {**reverse_spans(before, after), **followup}
    RECEIPT.write_text(json.dumps({'base': BASE, 'files': files}, indent=2) + '\n')


if __name__ == '__main__':
    generate()
