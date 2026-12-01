# 0119. December Home idle hat

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** ✅ Implemented
- **Priority:** Low

## Context

Home already spins the logo twice when the app sits idle. The owner selected Cuff Flex
for December and wants the hat to stay on the Home wordmark after the intro.

## Decision

Home displays the December hat on the wordmark throughout the season, including between
spins. The intro holds its hat during the reveal, then hands off to the resting Home
hat. The two logo spins and the cuff movement share one animation clock. The hat's
brim follows the logo's rim and the fur compresses during the tip before returning to
its resting shape. About uses the same wordmark without a Home decoration.

When Skip or Disable reveals Home, the resting hat appears with the wordmark. Resizing
the window during the intro keeps the rolling mark aimed at the Home wordmark. Idle
spins and snowfall continue while Home remains visible in an unfocused window.

The public website's header and menu use the same resting shape and Copenhagen calendar.
The browser app also keeps that shape on its loading logo while Wasm starts. The hat
stays still above the loading spinner and the running Qt app uses Home's idle animation.
The browser intro and loading logo share a centre as the viewport changes.

The shared brim curves down over the mark's outer ring. Qt Quick renders the hat paths
with its antialiased curve renderer when available so the edges stay smooth on high-density displays.
The intro's last frame, Home's resting hat and the web logos use the same pose and contact shadow.
