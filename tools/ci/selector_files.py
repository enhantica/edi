# SPDX-License-Identifier: BSD-3-Clause
"""The test files CI's selector job runs, one a line: ci-shards.json `selector`.

With the word builders, the files of the job `app builders` instead: ci-shards.json `builders`.
With --ignore, each line is --ignore=<file>, for the runs that leave them out.
"""

import json
import sys
from pathlib import Path

SHARDS = Path(__file__).with_name('ci-shards.json')
LISTS = json.loads(SHARDS.read_text(encoding='utf-8'))
FILES = LISTS['selector']

if __name__ == '__main__':
    words = sys.argv[1:]
    prefix = '--ignore=' if '--ignore' in words else ''
    chosen = LISTS['builders'] if 'builders' in words else FILES
    sys.stdout.reconfigure(newline='\n')
    print('\n'.join(prefix + name for name in chosen))
