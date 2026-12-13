"""Append the committed Si SEPD start-2 re-pin to its retention history."""

import hashlib
import json

from tests.fixtures.example_catalogue.capture_adaptations import HERE, ROOT, committed
from tests.fixtures.example_catalogue.capture_retained_stops import require_pin_values_only

NAME = 'docs/user/cli/pd-neut-tof_si-sepd_start-2/expected.json'
COMMIT = 'e6773e35bb52f8ed03ea14ab5972f90587cec6fa'


def main():
    before, after = (committed(revision, NAME) for revision in (COMMIT + '^', COMMIT))
    target = HERE / 'retention-adaptations.json'
    document = json.loads(target.read_text())
    row = document['files'][NAME]
    before_hash = hashlib.sha256(before).hexdigest()
    assert before == row['after'].encode() and before_hash == row['after_sha256'], (
        'The SEPD retake must extend the existing complete retained replacement'
    )
    assert (ROOT / NAME).read_bytes() == after, (
        'The live SEPD pin must equal every byte of the reviewed committed retake'
    )
    require_pin_values_only(json.loads(before), json.loads(after))
    row['later_retake'] = {
        'source_commit': COMMIT,
        'reason': (
            'Crysta TOF selection changes the fit path to the same minimum. '
            'Ladder iterations 13 → 19, ladder Rwp 0.06941004752 → 0.06941004464, '
            'and fast-descent iterations 11 → 15 are exact regression re-pins. '
            'References, tolerance fields and other values are preserved.'
        ),
        'before_sha256': before_hash,
        'after_sha256': hashlib.sha256(after).hexdigest(),
        'after': after.decode(),
    }
    target.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
