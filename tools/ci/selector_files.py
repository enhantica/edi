# SPDX-License-Identifier: BSD-3-Clause
"""The test files CI's selector job runs, one a line: ci-shards.json `selector`.

With --ignore, each line is --ignore=<file>, for the runs that leave them out.
"""

import json
import sys
from pathlib import Path

SHARDS = Path(__file__).with_name('ci-shards.json')
FILES = json.loads(SHARDS.read_text(encoding='utf-8'))['selector']

if __name__ == '__main__':
    prefix = '--ignore=' if sys.argv[1:] == ['--ignore'] else ''
    sys.stdout.reconfigure(newline='\n')
    print('\n'.join(prefix + name for name in FILES))
