# SPDX-License-Identifier: BSD-3-Clause
"""Change the text of an example project for a test."""


def replaced(text, old, new):
    """Return `text` with its one `old` changed to `new`.

    A plain `str.replace` changes nothing, and says nothing, when the example lacks the line.
    """
    found = text.count(old)
    assert found == 1, f'The example must have {old!r} once, and has it {found} times'
    return text.replace(old, new)
