# SPDX-License-Identifier: BSD-3-Clause
"""Project the committed per-PR runtime bank into pytest-split's core timing format."""

from __future__ import annotations

import json
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/checks'))

import per_pr_runtimes as runtime  # noqa: E402

FLOOR = 0.01  # seconds


def covers(path: str, selection: str) -> bool:
    """A pytest file or directory argument covers exactly this path or its children."""
    return path == selection or path.startswith(selection.rstrip('/') + '/')


def weights(bank: Path, arguments: list[str]) -> dict[str, float]:
    """Use only the measured Python nodes in the current core selection."""
    included = [arg for arg in arguments if not arg.startswith('-')]
    excluded = [arg.removeprefix('--ignore=') for arg in arguments if arg.startswith('--ignore=')]
    if not included:
        raise ValueError('core durations: the core suite has no file selection')
    _, measured = runtime.load_manifest(bank)
    setup = runtime.load_module_costs(bank)
    timers, files = {}, {}
    for node, elapsed in measured.items():
        path, _, test = node.partition('::')
        if (
            test
            and path.endswith('.py')
            and any(covers(path, item) for item in included)
            and not any(covers(path, item) for item in excluded)
        ):
            timers[node] = elapsed
            files[node] = path
    if not timers:
        raise ValueError('core durations: no measured Python node in the selected core suite')
    by_file = Counter(files.values())
    # The bank keeps module setup separate. Share it over that module's measured nodes. A node the
    # bank times at 0 still costs something: pytest-split puts every zero on the same part.
    return {
        node: max(FLOOR, round(elapsed + setup.get(files[node], 0) / by_file[files[node]], 6))
        for node, elapsed in timers.items()
    }


def main() -> None:
    output, *selection = sys.argv[1:]
    config = json.loads((ROOT / 'tools/ci/test-durations.json').read_text(encoding='utf-8'))
    bank = ROOT / config['bank']
    try:
        recorded = weights(bank, selection)
    except (OSError, ValueError, runtime.ManifestError) as error:
        raise SystemExit(f'core durations: {error}') from error
    Path(output).write_text(json.dumps(recorded, separators=(',', ':')) + '\n', encoding='utf-8')
    print(f'core durations: {len(recorded)} measured Python timings from {config["bank"]}')


if __name__ == '__main__':
    main()
