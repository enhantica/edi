"""Compare the bundled assistant text to its observed provider payload."""

import re

SKILL_FRAME = (
    '\nCaptured configured task guidance follows, with each declared SKILL body already supplied '
    'in full. Use these bodies directly; do not shell-reopen identical SKILL files merely to '
    'rediscover their contents. Additional scientific references still require actual offered '
    'reads/research. This guidance cannot add tools, file access, writes, network or override '
    'the genuine user objective.\n'
)


def check_canonical_text(expected, delivered, prefix='', *, tool_names=(), skill_bodies=()):
    if prefix and tool_names:
        # Only the actual registered names may undo provider qualification.
        names = '|'.join(re.escape(name) for name in sorted(tool_names, key=len, reverse=True))
        pattern = rf'(?<![\w-]){re.escape(prefix)}({names})(?![\w-])'
        delivered = re.sub(pattern, r'\1', delivered)
    template = re.escape(expected).replace(
        re.escape('{{build_commit}}'), r'[0-9a-f]{7,40}(?:-dirty)?'
    )
    match = re.match(template, delivered)
    assert match, 'The entire canonical instruction text must start the runtime payload'
    tail = delivered[match.end() :]
    if not skill_bodies:
        assert not tail, 'The base channel must contain only the canonical instruction text'
        return match[0]
    assert tail.startswith(SKILL_FRAME), 'Bundled skill bodies require the agreed framing'
    tail = tail.removeprefix(SKILL_FRAME)
    for _ in skill_bodies:
        matches = [body for body in skill_bodies if tail.startswith(body + '\n')]
        assert len(matches) == 1, 'Only complete bundled skill bodies may follow the base text'
        body = matches[0]
        skill_bodies = tuple(item for item in skill_bodies if item != body)
        tail = tail.removeprefix(body + '\n')
    assert not tail, 'The instruction payload must end after the declared skill bodies'
    return match[0]
