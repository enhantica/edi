"""The scope a save writes for a fit recorded before the item existed (edi ADR-0154).

"Without scan settings it is the project's own fit. Beside a scan the file does not say whether the
scan or its template was fitted, so the scope is unknown." The answer is read from the project's
own files, never from an engine.
"""

import re
from pathlib import Path

LINE = re.compile(rb'(?m)^_fit_result\.scope[ \t]+(\S+)[ \t]*\r?\n')
SCOPES = {'single', 'joint', 'independent', 'scan', 'series', 'unknown'}


def recorded(project):
    """The scope of the fit result `project` holds; None when it holds no fit result."""
    path = Path(project) / 'analysis/analysis.edi'
    analysis = path.read_bytes() if path.is_file() else b''
    stated = LINE.findall(analysis)
    if stated:
        (scope,) = stated
        assert scope.decode() in SCOPES, 'A stated scope is one of the documented words'
        return scope.decode()
    if not re.search(rb'(?m)^_fit_result\.\w+[ \t]+\S', analysis):
        return None
    return own_fit(project, analysis)


def own_fit(project, analysis):
    if re.search(rb'(?m)^_sequential_fit\.data_dir[ \t]+[^\s.?]', analysis):
        return 'unknown'
    experiments = sum(
        len(re.findall(rb'(?mi)^[ \t]*data_\S', path.read_bytes())) or 1
        for path in (Path(project) / 'experiments').glob('*.edi')
    )
    if experiments < 2:
        return 'single'
    mode = re.search(rb'(?m)^_fitting_mode\.type[ \t]+(\S+)', analysis)
    return 'independent' if mode and mode[1] == b'independent' else 'joint'


def without_scope(saved, expected):
    """The saved analysis before the item, after checking the one line that was added."""
    found = [scope.decode() for scope in LINE.findall(saved)]
    assert found == ([] if expected is None else [expected]), (
        f'A saved fit result states its scope once, by the rule of ADR-0154: {found}'
    )
    return LINE.sub(b'', saved)
