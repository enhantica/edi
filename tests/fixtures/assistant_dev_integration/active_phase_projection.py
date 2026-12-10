"""Apply the declared phase-width migration to the archived absorption projection."""

import hashlib
import json
from pathlib import Path

HERE = Path(__file__).parent
HEADER = b'// Active-domain projection of the immutable frozen codec; see README.md.\n'
RETIRED_ABSORPTION = b'    put_optional_parameter(out, experiment.absorption.abscor2, scope);\n'


def project_phase_widths(absorption_projection):
    receipt = json.loads((HERE / 'phase-stamp-codec.json').read_text())
    if hashlib.sha256(absorption_projection).hexdigest() != receipt['before_sha256']:
        raise ValueError(
            'The phase-width migration requires the exact archived absorption projection'
        )
    lines = absorption_projection.splitlines(keepends=True)
    pieces = []
    cursor = 0
    for edit in receipt['changes']:
        offset = edit['line_offset']
        previous = edit['before'].encode().splitlines(keepends=True)
        end = offset + len(previous)
        if not cursor <= offset <= end <= len(lines) or lines[offset:end] != previous:
            raise ValueError(
                'Each phase-width edit must reach its declared original bytes in order'
            )
        pieces.extend(lines[cursor:offset])
        pieces.append(edit['after'].encode())
        cursor = end
    pieces.extend(lines[cursor:])
    projected = b''.join(pieces)
    if hashlib.sha256(projected).hexdigest() != receipt['after_sha256']:
        raise ValueError('The projection must match the complete recorded phase-width codec')
    return projected
