"""Preserve the runtime bank and record completed focused acceptance nodes."""

import argparse
import re
from pathlib import Path

from tools.checks import per_pr_runtimes as runtime


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    log = args.log.read_text()
    completed = re.findall(r'^(tests/\S+) (?:PASSED|FAILED)\b', log, re.MULTILINE)
    count = re.search(r'collected (\d+) items', log)
    if count is None or len(completed) != int(count.group(1)):
        message = 'Every focused node must complete before recording its cost'
        raise ValueError(message)
    existing = runtime.MANIFEST.read_text()
    kept = runtime._measured_values_in(existing)
    holes = runtime._unmeasured_reasons(existing)
    durations = runtime.parse_durations(log)
    for node in completed:
        kept[node] = durations.get(node, 0.0)
        holes.pop(node, None)
    collected = sorted(set(kept) | set(holes))
    costs = runtime._banked_module_costs(existing, collected)
    runtime._write_banked(
        kept, holes, costs, 'symmetry_mode_fitting/bank.py: focused run', collected
    )
    runtime.load_manifest()


if __name__ == '__main__':
    main()
