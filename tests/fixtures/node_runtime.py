"""The Node interpreter of the test's own Pixi environment, on every platform."""

from __future__ import annotations

import os
import sys
from pathlib import Path

# Seconds for one small script. Node starts in a fraction of one, but a busy CI machine can hold
# it back for several, and the limit is only there to end a script that hangs.
NODE_SECONDS = 30


def environment_node() -> Path:
    """Where conda puts Node: `bin/node` on Linux and macOS, `node.exe` at the root on Windows."""
    prefix = Path(sys.prefix)
    return prefix / 'node.exe' if os.name == 'nt' else prefix / 'bin/node'
