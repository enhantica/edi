"""Bank added aliases from a serial run and its isolated failure follow-up.

The full run overlapped the hub quick sweep. Keep its valid measurements and
record the exact twenty timeout/over-bound nodes from the subsequent serial run.
Both original failure logs remain evidence; no minimum-of-many timing is selected.
"""

import argparse
import json
from pathlib import Path

from tools.checks import per_pr_runtimes as runtime


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('proof', type=Path)
    proof = parser.parse_args().proof
    collected = runtime.collect_nodeids()
    text = runtime.MANIFEST.read_text()
    kept = runtime._measured_values_in(text)
    holes = runtime._unmeasured_reasons(text)
    modules = runtime.load_module_costs()
    original = kept.copy()
    targets = set(json.loads((proof / 'edi-alias-nodes.json').read_text()))
    followup = set(json.loads((proof / 'edi-alias-settled-nodes.json').read_text()))
    if len(targets) != 4800 or len(followup) != 20 or not followup <= targets:
        message = 'The completed alias cohort and its exact failure followup must be identified'
        raise ValueError(message)
    for stem, nodes in (('edi-aliases', targets - followup), ('edi-alias-settled', followup)):
        costs = 'edi-alias-costs.json' if stem == 'edi-aliases' else stem + '-costs.json'
        rows, missing, fresh_costs = runtime._focused_rows(
            proof / (stem + '.log'), proof / costs, sorted(nodes)
        )
        if missing or set(rows) != nodes:
            message = 'Every newly banked alias must have completed successfully in its named run'
            raise ValueError(message)
        kept.update(rows)
        for name, value in fresh_costs.items():
            modules.setdefault(name, value)
    if any(kept[node] != value for node, value in original.items()):
        message = 'The added alias cohort must preserve every preceding runtime measurement'
        raise ValueError(message)
    runtime._write_banked(
        kept,
        holes,
        modules,
        'magnetic_isotropy/bank_aliases.py: full serial cohort and isolated followup',
        collected,
    )
    runtime.load_manifest()


if __name__ == '__main__':
    main()
