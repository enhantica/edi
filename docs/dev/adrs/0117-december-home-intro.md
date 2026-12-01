# 0117. December Home intro

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** ✅ Implemented
- **Priority:** Low

## Context

`HomeIntro.qml` and the browser start page play the same wordmark entrance. The December
version adds a hat to that entrance and uses the approved Snowy Cuff Long and Gentle Give motion.

## Decision

Choose the version once when the intro starts, using the calendar month in `Europe/Copenhagen`.
The seasonal version runs from December 1 through December 31. The January through November
version continues to use the standard roll. The setting and skip controls apply year-round.

The desktop intro and browser start page share the roll, squash, recoil and hat geometry in
`DecemberIntro.js`. The hat follows the mark's position and settles independently of its rotation.
The browser uses an atlas so the compositor can keep the hat moving during startup.
