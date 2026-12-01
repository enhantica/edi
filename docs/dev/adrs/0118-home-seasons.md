# 0118. Seasonal effects on Home

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** ✅ Implemented
- **Priority:** Low

## Context

The approved High Flakes design adds a quiet background animation to the December Home
page. The desktop and browser intros already use a December hat.

## Decision

`HomeSeasons.js` lists the annual date ranges and names the intro, ambience and idle decoration separately.
It selects the first matching inclusive range on the Copenhagen calendar, including ranges
that span New Year. Date lookup is separate from effects so a holiday can define each
surface. Each surface resolves its effect name to a local component. A future holiday
registers its range and whichever components it uses.

December 1 through 31 selects Snowy Cuff Long for the intro, High Flakes for Home and
[Cuff Flex](0119-december-home-idle-hat.md) for the idle decoration.
The flakes fade in the upper part of Home and leave clearance around the wordmark and
controls. Home refreshes season selection on entry and at minute boundaries while it is
visible. Snowfall waits for the intro to finish and runs while Home is visible.
