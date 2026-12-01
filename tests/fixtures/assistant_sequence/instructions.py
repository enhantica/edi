"""Compare the bundled assistant text to its observed provider payload."""

import re


def check_canonical_text(expected, delivered, prefix=''):
    # Provider qualification affects only the existing locally registered tool names.
    if prefix:
        pattern = rf'(?<![\w-]){re.escape(prefix)}([\w_]+)'
        delivered = re.sub(pattern, r'\1', delivered)
    template = re.escape(expected.strip()).replace(
        re.escape('{{build_commit}}'), r'[0-9a-f]{7,40}(?:-dirty)?'
    )
    assert re.search(template, delivered), (
        'The entire canonical instruction text must reach the runtime in its original order'
    )
    return delivered
