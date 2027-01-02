# 0117. Seasonal Home decorations

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** ✅ Implemented
- **Priority:** Low

## Context

Home plays a wordmark intro when the app starts (desktop `HomeIntro.qml`, browser `app/web/intro.js`) and spins the
logo twice after 30 s without input. The maintainers wanted these to change for a season, starting with December,
without a separate code path per holiday.

## Decision

The intro's sentence, in any season, stands in one line; where that does not fit with its margins it stands in two
centred lines, "Making diffraction" and "data analysis easy", with letters of the same size and the same course in time.

1. **Seasons are dated ranges on the Copenhagen calendar.** `HomeSeasons.js` lists each season as an inclusive
   month/day range (one may span New Year) and the first matching range applies. The day is read in
   `Europe/Copenhagen` wherever the app runs: `ApplicationInfo.copenhagenCalendarDay()` on the desktop, the browser's
   `Intl` time zone on the web. Outside every range, and when the day cannot be read, everything is as the rest of
   the year.
2. **A season names one effect per surface, and each surface resolves its own.** A season names its intro, its Home
   ambience and its idle decoration separately. The intro, Home, the public website and the browser's loading logo
   each map a name to a local component and ignore names they do not know. A new season adds its range and the
   effects it uses.
3. **The intro picks its version once, when it starts.** Preferences' Intro animation, Skip and Disable apply to the
   seasonal intro as to the standard one. When Skip or Disable reveals Home, the intro's decoration fades with the
   intro over Home's own, so it is never missing in between. On the web, a resize invalidates the wordmark position
   while the intro is gliding or fading. The page holds the current frame, aligns to Home's newly reported position
   and resumes the fade from its current opacity.
4. **Effects run only while Home is shown.** Home reads the season when it is shown and again at each minute
   boundary while it stays shown. Its ambience waits for the intro to finish. Ambience and the season clock stop
   when another page is selected or the window is minimized, and keep running in a visible window without focus.
   A decoration stays with the wordmark as Home slides away. The outgoing page keeps its Home-specific vertical
   position even when the workflow status bar appears. Demo and test runs normally show none of the effects, and neither does the
   browser app in an automated browser, with `?intro=0` or for a reader who asks for reduced motion (the start page's
   rule for its intro).

### December

The first season runs from December 1 through December 31, every year.

- **Intro: Snowy Cuff Long.** The rolling mark wears a hat, with the Gentle Give roll, squash and recoil. The
  desktop intro and the browser start page share the roll and hat geometry in `DecemberIntro.js`; the browser draws
  the hat from an atlas so the compositor keeps it moving while Wasm starts. The hat follows the mark's position,
  settles independently of its rotation, and is held through the reveal so it hands off to Home's resting hat.
- **Ambience: High Flakes.** A few flakes fall in the upper part of Home and fade out around the wordmark and the
  links, keeping that clearance when the window is resized.
- **Idle decoration: Cuff Flex.** The hat stays on Home's wordmark for the season. During each idle spin the cuff
  flexes on the spin's own clock: the brim follows the logo's rim and the fur compresses at the tip, then returns.
  About shows the same wordmark without the hat.
- **Website and browser.** The website's header and menu logos and the browser's loading logo show the resting hat,
  still, on the same calendar; the running browser app then uses Home's idle animation. The website loads the season
  scripts in the page head and puts the hat on as each logo is parsed, so no page shows the plain logo first. Every
  page but the home page, which has its own animation, shows High Flakes in the header band above the full-width
  rule: a canvas over the band that takes no space or clicks, draws at 24 frames a second while the page is shown,
  and stays off when the reader asks for reduced motion.

The intro's last frame, Home's resting hat and the web logos share one pose and contact shadow. Qt Quick draws the
hat with its antialiased curve renderer where available, so its edges stay smooth on high-density displays.

### January

The second season runs from January 1 through January 31, every year.

- **Intro: Snow Bank.** A short patch of snow lies around the logo's place. The mark rolls in as in December, without
  the hat, pushes up a small bank on its right and stops. The bank stands between the mark and the name and leaves the
  letters free. A few flakes fly up and fall back at once; there is no cloud of dust. The patch has one straight lower edge, and the snow only rises from it.
- **Resting picture.** Home's wordmark keeps the patch for the season, behind and in front of the mark. Its level never
  changes once the snow has settled, and no falling snow lands on it. About shows the same wordmark without the snow.
- **A turning logo.** Each turn of the loading logo and of Home's idle spin throws a few flakes up at the mark's foot,
  most where the turn is fastest. Each flies in a small arc to the side the foot is running at that moment: left
  while the mark turns clockwise, right while it turns the other way. They rise from behind the front snow and fall back
  into it at once, clear of the letters. One list in `JanuarySnow.js` serves both; on the start page each flake is a
  compositor animation started together with the mark's, as the page is busy then.
- **Ambience: High Flakes**, the same as in December.
- **Browser start page.** Every moment of the snow is drawn into a canvas before the intro starts, and the compositor
  steps from tile to tile while Wasm starts. The loading logo lies in the settled snow.
- **Website.** The header and menu logos lie in the settled snow, a still picture in the page's light or dark colours.
- **One recording.** The snow is simulated once, by `app/web/make_january_snow.mjs`, and recorded in
  `JanuarySnowFrames.js`: the heights of the two layers 40 times a second while they move, their heights at rest, and
  each flake's start. `JanuarySnow.js` draws any moment of it with the canvas calls that Qt Quick and a web page share.
  Nothing is simulated while the intro plays, and every surface ends on the same picture. A wider window makes the roll
  longer and faster; the recording is played faster with it, so the snow moves as the mark reaches it.

## Consequences

- A season is a range and a few named components; nothing else in the app changes.
- The hat's and the snow's geometry live in shared JavaScript that the desktop, the browser app and the website all load, so a
  change to them shows everywhere at once.
- Every season costs drawing on Home while it is shown, and nothing while Home is hidden.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| The user's local calendar | Rejected: the website, the browser app and the desktop app would change on different days in different places. |
| Simulating the snow while the intro plays | Rejected: the browser's main thread is busy starting the app, and each surface could end on a different picture. |
| One switch per holiday in each surface | Rejected: every new season would touch the intro, Home and the website. |
