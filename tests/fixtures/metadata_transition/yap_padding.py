"""Keep the frozen SPODI oracles across the declared unmeasured padding edit."""

import hashlib

EXPERIMENT = 'docs/user/cli/pd-neut-cwl_yap-spodi_3k/project/experiments/spodi.edi'
# Whole-source hashes from the committed fixture before and after the padding edit.
BEFORE = 'a016eb4af2fc5d41edb10a081410bd6240ea96c3fa7c25f1a878cf893d2f3737'
AFTER = '91467c934fb9dc552e488270f01bce438ac2f1d23fad164eb8df50e5e0621ae5'
PAD_AXIS = tuple(f'{i / 100:.2f}'.rstrip('0').rstrip('.') for i in range(200, 400, 5))
DATA_HEADER = b'_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
SAVED_DATA_HEADER = DATA_HEADER.replace(b'_data.two_theta\n', b'_data.two_theta\n_data.id\n')
REGION_HEADER = b'_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
PAD_ROWS = ''.join(f'{x} 0 0\n' for x in PAD_AXIS).encode()
REGION_AFTER = REGION_HEADER + b'1 153.95 180\n\n'
REGION_BEFORE = REGION_HEADER + b'1 0 4\n2 153.95 180\n\n'


def previous_bytes(data):
    if hashlib.sha256(data).hexdigest() != AFTER:
        return data
    before = data.replace(DATA_HEADER + PAD_ROWS, DATA_HEADER, 1).replace(
        REGION_AFTER, REGION_BEFORE, 1
    )
    assert hashlib.sha256(before).hexdigest() == BEFORE, (
        'The padded SPODI source changes only its authored padding and stored low-angle region'
    )
    return before


def restore_saved(data):
    assert data.count(SAVED_DATA_HEADER) == data.count(REGION_AFTER) == 1, (
        'The SPODI experiment retains the exact zero-weight padding and sole authored region'
    )
    prefix, _, saved_data = data.partition(SAVED_DATA_HEADER)
    rows, separator, after = saved_data.partition(b'\n\n')
    restored = []
    for index, row in enumerate(rows.splitlines(), start=1):
        x, observation_id, y, su = row.split(b' ')
        assert observation_id == str(index).encode(), (
            'The saved SPODI observations are numbered in row order'
        )
        if index <= len(PAD_AXIS):
            assert (x, y, su) == (PAD_AXIS[index - 1].encode(), b'0', b'0'), (
                'Each authored SPODI padding row survives the save at its original coordinate'
            )
        else:
            restored.append(b' '.join((x, str(index - len(PAD_AXIS)).encode(), y, su)))
    assert len(restored) == 2959, 'All original measured SPODI rows are present in the save'
    projected = prefix + SAVED_DATA_HEADER + b'\n'.join(restored) + (separator or b'\n') + after
    return projected.replace(REGION_AFTER, REGION_BEFORE, 1)


def reader_values(name, expected, source):
    if name != EXPERIMENT or previous_bytes(source) == source:
        return expected
    assert (
        expected['_excluded_region_id'] == ['1', '2']
        and expected['_excluded_region_start'] == ['0', '153.95']
        and expected['_excluded_region_end'] == ['4', '180']
    ), 'The frozen SPODI reader pin has the original low-angle and authored upper regions'
    count = len(expected['_data_two_theta'])
    assert expected['_data_id'] == [str(i) for i in range(1, count + 1)], (
        'The frozen SPODI reader pin numbers measured rows in source order'
    )
    return {
        **expected,
        '_excluded_region_id': ['1'],
        '_excluded_region_start': ['153.95'],
        '_excluded_region_end': ['180'],
        '_data_id': [str(i) for i in range(1, count + len(PAD_AXIS) + 1)],
        '_data_two_theta': [*PAD_AXIS, *expected['_data_two_theta']],
        '_data_intensity_meas': ['0'] * len(PAD_AXIS) + expected['_data_intensity_meas'],
        '_data_intensity_meas_su': ['0'] * len(PAD_AXIS) + expected['_data_intensity_meas_su'],
    }
