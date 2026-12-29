#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""The stand-in assistant; its conversation is marked as the app's own, so text is kept."""

import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools' / 'dev'))
import assistant_peer

plain = assistant_peer.answer


def answer(request: dict) -> dict:
    """The reply of tools/dev/assistant_peer.py, with two more fields for the conversation."""
    reply = plain(request)
    if 'thread' in reply:
        reply['thread'] |= {'originator': 'edi', 'updatedAt': int(time.time())}
    return reply


assistant_peer.answer = answer
assistant_peer.main()
