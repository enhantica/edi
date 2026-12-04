"""Preserve the timing bank and add the newly measured isotropy tests canonically."""

import argparse
import re
from pathlib import Path

from tools.checks import per_pr_runtimes as runtime


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('proof', type=Path)
    args = parser.parse_args()
    log = args.proof / 'edi-all-new.log'
    costs = args.proof / 'edi-fixture-costs.json'
    print('Collecting the Edi runtime inventory', flush=True)
    collected = runtime.collect_nodeids()
    text = runtime.MANIFEST.read_text()
    kept = runtime._measured_values_in(text)
    holes = runtime._unmeasured_reasons(text)
    modules = runtime.load_module_costs()
    targets = re.findall(r'^(tests/\S+) (?:PASSED|FAILED|ERROR)\b', log.read_text(), re.MULTILINE)
    targets = sorted(set(targets))
    if len(targets) != 13:
        message = 'Every new Edi gate must reach a completed result before banking'
        raise ValueError(message)
    rows, new_holes, new_costs = runtime._focused_rows(log, costs, targets)
    for node in rows:
        holes.pop(node, None)
    for node in new_holes:
        kept.pop(node, None)
    kept.update(rows)
    holes.update(new_holes)
    modules.update(new_costs)
    runtime._write_banked(
        kept, holes, modules, 'magnetic_isotropy/bank.py: focused offline gate run', collected
    )
    runtime.load_manifest()


if __name__ == '__main__':
    main()
