"""The nightly comparison of a scan's fit time with the last published release."""

import json
import os
from pathlib import Path

from tests.fixtures.scan_pair.measure import context
from tests.fixtures.scan_pair.oracle import paired


def test_scan_fit_time_is_within_five_percent_of_the_last_release():
    location = os.environ.get('EDI_SCAN_PAIR_EVIDENCE')
    assert location, 'The performance job must name the times it measured'
    path = Path(location)
    assert path.is_file(), 'Missing times must fail instead of skipping the comparison'
    paired(json.loads(path.read_text(encoding='utf-8')), context())
