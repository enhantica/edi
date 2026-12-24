"""Compare immutable writer bytes across the declared Joint/row-ID transitions.

Only the exact non-Joint weights block and fit-state identity cells may differ.
Fit-state slots retain their historical compact grammar; public alias names use
category and field names. Every numeric value and unrelated byte stays compared.
"""

import math
import re
from pathlib import Path

from tests.fixtures.stored_loop_ids.historical_bytes import TOKEN, loop_ids

WEIGHTS = re.compile(
    rb'\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\n'
    rb'(?:[^\s_#][^\s]*[ \t]+[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?\n)+'
)


def without_nonjoint_weights(previous):
    modes = re.findall(rb'(?m)^_fitting_mode.type\s+(\S+)\s*$', previous)
    if modes == [b'joint']:
        return previous
    if modes not in ([b'single'], [b'sequential'], [b'independent'], []):
        message = 'The frozen weights transition needs one declared supported fitting mode'
        raise ValueError(message)
    matches = list(WEIGHTS.finditer(previous))
    if len(matches) > 1:
        message = 'The frozen writer must carry at most one exact weights loop'
        raise ValueError(message)
    return WEIGHTS.sub(b'', previous, count=1)


def fit_rows(data):
    tags = []
    start = None
    offsets = []
    offset = 0
    for line in data.splitlines(keepends=True):
        word = line.strip()
        if word == b'loop_':
            tags = []
            start = None
        elif word.startswith(b'_') and start is None:
            tags.append(word)
        elif tags and word and not word.startswith(b'#'):
            if b'_fit_parameter.id' in tags:
                cells = list(TOKEN.finditer(line))
                if len(cells) != len(tags):
                    message = 'The frozen fit-state transition needs complete rows'
                    raise ValueError(message)
                cell = cells[tags.index(b'_fit_parameter.id')]
                offsets.append((offset + cell.start(), offset + cell.end(), cell.group()))
                start = offset
            elif start is not None:
                tags = []
        offset += len(line)
    return offsets


def old_fit_state_bytes(previous, emitted, source):  # noqa: PLR0914 - exact byte transition
    before = fit_rows(previous)
    after = fit_rows(emitted)
    if len(before) != len(after):
        message = 'An ID migration cannot change the frozen fit-state row population'
        raise ValueError(message)
    edits = []
    for (_, _, old), (start, end, new) in zip(before, after, strict=True):
        if old == new:
            continue
        ordinal = re.fullmatch(rb'([^.]+)\.background\[(\d+)\]', old)
        scale = re.fullmatch(rb'([^.]+)\.(scale|march_r|march_random_fract)', old)
        if ordinal:
            name, index = ordinal.groups()
            experiment = (Path(source) / 'experiments' / (name.decode() + '.edi')).read_bytes()
            rows = loop_ids(experiment, b'_background')
            if int(index) >= len(rows):
                message = 'The historical fit-state slot must reach its declared input row'
                raise ValueError(message)
            prefix = name + b'.background.' + rows[int(index)][2]
            accepted = {prefix, prefix + b'.intensity'}
        elif scale:
            name, field = scale.groups()
            experiment = (Path(source) / 'experiments' / (name.decode() + '.edi')).read_bytes()
            # Frozen single-phase inputs declare one link. Never guess a phase from a live model.
            matches = re.findall(
                rb'loop_\n_linked_structure.structure_id\n_linked_structure.scale\n'
                rb'([^\s]+)\s+[^\n]+\n',
                experiment,
            )
            if len(matches) != 1:
                message = 'The compact phase-slot migration needs one frozen declared link'
                raise ValueError(message)
            phase = matches[0]
            category = b'linked_structure' if field == b'scale' else b'preferred_orientation'
            accepted = {
                name + b'.' + phase + b'.' + field,
                name + b'.' + category + b'.' + phase + b'.' + field,
            }
        else:
            message = 'The ID transition cannot exempt an unrelated fit-state identity'
            raise ValueError(message)
        if new not in accepted:
            message = 'A migrated fit-state slot must name exactly its frozen row ID'
            raise ValueError(message)
        edits.append((start, end, old))
    for start, end, old in reversed(edits):
        emitted = emitted[:start] + old + emitted[end:]
    return emitted


def current_fit_state_bytes(previous, source):
    """Convert only archived fit-state keys using the archive's declared input rows.

    This prepares a current-format disposable input; it never allows an older
    spelling through a product reader or obtains any numeric cell from an engine.
    """
    edits = []
    for start, end, key in fit_rows(previous):
        ordinal = re.fullmatch(rb'([^.]+)\.background\[(\d+)\]', key)
        phase_slot = re.fullmatch(rb'([^.]+)\.(scale|march_r|march_random_fract)', key)
        if ordinal:
            block, index = ordinal.groups()
            experiment = (Path(source) / 'experiments' / (block.decode() + '.edi')).read_bytes()
            rows = loop_ids(experiment, b'_background')
            if int(index) >= len(rows):
                message = 'An archived slot must identify a complete declared background row'
                raise ValueError(message)
            current = block + b'.background.' + rows[int(index)][2]
        elif phase_slot:
            block, field = phase_slot.groups()
            experiment = (Path(source) / 'experiments' / (block.decode() + '.edi')).read_bytes()
            phases = re.findall(
                rb'loop_\n_linked_structure.structure_id\n_linked_structure.scale\n'
                rb'([^\s]+)\s+[^\n]+\n',
                experiment,
            )
            if len(phases) != 1:
                message = 'An archived phase slot must identify its one declared structure'
                raise ValueError(message)
            current = block + b'.' + phases[0] + b'.' + field
        else:
            continue
        edits.append((start, end, current))
    for start, end, current in reversed(edits):
        previous = previous[:start] + current + previous[end:]
    return previous


_START_TAGS = (
    b'_fit_parameter.id',
    b'_fit_parameter.start_value',
    b'_fit_parameter.start_uncertainty',
    b'_fit_parameter.start_tied',
)
_LIST_TAGS = (
    b'_fit_result_parameter.id',
    b'_fit_result_parameter.value',
    b'_fit_result_parameter.uncertainty',
)
_STATE_TAGS = (b'_fit_start_state.id', b'_fit_start_state.uncertainty')


def _saved_loop(data, tags):
    """The span of the one loop with exactly these columns, and its rows' cells."""
    category = tags[0].split(b'.', 1)[0] + b'.'
    lines = data.splitlines(keepends=True)
    words = [line.strip() for line in lines]
    named = [index for index, word in enumerate(words) if word.startswith(category)]
    if not named:
        return None
    start, end = named[0], named[0] + len(tags)
    assert start > 0, 'Saved columns must follow the loop marker'
    assert words[start - 1] == b'loop_', 'The saved columns belong to a complete loop'
    assert tuple(words[start:end]) == tags, 'The saved loop has exactly its declared columns'
    assert named == list(range(start, end)), 'The saved record has exactly one such loop'
    rows = []
    while end < len(lines) and words[end] and not words[end].startswith((b'_', b'loop_', b'#')):
        cells = [cell.group() for cell in TOKEN.finditer(lines[end])]
        assert len(cells) == len(tags), 'Every saved row fills each column once'
        rows.append(cells)
        end += 1
    assert rows, 'A saved loop has at least one row'
    # The blank line before a loop separates it from the category above.
    first = start - 1
    if first > 0 and not words[first - 1]:
        first -= 1
    return sum(map(len, lines[:first])), sum(map(len, lines[:end])), rows


def _name(cell):
    return cell.decode().strip('\'"')


def historical_fit_membership(emitted, *, fitted_ids=frozenset()):
    """Project the verified list of fitted parameters and the start states off a saved record.

    Both loops stand beside the four Start columns, which keep their earlier bytes.
    `fitted_ids` are the unique names the fit varied.
    """
    assert b'_fit_parameter.fitted' not in emitted, (
        'A saved Start loop has no fitted column: the fit result alone names what it varied'
    )
    starts = _saved_loop(emitted, _START_TAGS)
    states = _saved_loop(emitted, _STATE_TAGS)
    listed = _saved_loop(emitted, _LIST_TAGS)
    start_cells = {_name(row[0]): row for row in starts[2]} if starts else {}
    assert len(start_cells) == (len(starts[2]) if starts else 0), (
        'Each saved Start row keeps its own parameter identity'
    )
    named = set()
    if listed and listed[2] != [[b'.', b'.', b'.']]:
        for name, value, uncertainty in listed[2]:
            assert _name(name) not in named, 'Each fitted parameter is listed once'
            named.add(_name(name))
            assert math.isfinite(float(value)), 'A listed parameter has its fitted value'
            assert uncertainty == b'?' or 0 <= float(uncertainty) < math.inf, (
                'A listed parameter has a known s.u. or is marked undetermined'
            )
    assert named == set(fitted_ids), (
        'Saved membership must agree with the independently declared fitted set'
    )
    if states:
        without = [_name(row[0]) for row in states[2]]
        assert len(without) == len(set(without)), 'Each start state names its parameter once'
        for name, state in states[2]:
            assert state == b'none', 'The start states name only parameters without an s.u.'
            assert _name(name) in start_cells, 'Each start state belongs to a saved Start row'
            row = start_cells[_name(name)]
            assert row[2] == b'.' or b'=.' in row[3], (
                'A start state may not contradict a number in the Start row'
            )
    for span in sorted((loop for loop in (states, listed) if loop), reverse=True):
        emitted = emitted[: span[0]] + emitted[span[1] :]
    return emitted
