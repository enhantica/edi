# 0119. Lesson records and the learning path

- **Status:** Accepted
- **Date:** 2026-12-01
- **Implementation:** ✅ Implemented — the records, now 46, and from them the pages, the notebooks, the command-line
  runs and the app's tutorials
- **Priority:** High

Amends [ADR-0048](0048-one-example-catalogue.md), [ADR-0064](0064-built-in-tutorials.md),
[ADR-0080](0080-the-case-record.md) and [ADR-0082](0082-built-in-tutorials-from-the-docs-plans.md), one change each.

Amended by [ADR-0120](0120-tutorial-inspection-before-a-release.md): every lesson is replayed and inspected before a
release.

## Context

The tutorials grew one per case: each walks a whole case in the App, in Python and on the command line, so a learner
meets the same skill many times and none of them in order. A learning path teaches each skill once, in the lesson where
it belongs, and after that does it in one line with a link back. The three interfaces must keep matching step for step,
and a lesson must be checkable: that its steps still run on the build, and how long it takes.

## Decision

1. **Seven sections, 36 lessons.** 1 Getting started (1.1-1.3), 2 Structures (2.1-2.5), 3 Powder diffraction
   (3.1-3.11), 4 Single-crystal diffraction (4.1-4.3), 5 Magnetic structures (5.1-5.5), 6 Several phases and datasets
   (6.1-6.6), 7 AI assistant (7.1-7.3). `docs/user/lessons/sections.yml` lists them in order with their titles.
2. **One record per lesson**, `docs/user/lessons/records/<id>.yml`: its id, section, title, level, target minutes,
   prerequisite lessons, interfaces, what it teaches, its starting state, its ordered steps and its result checks,
   then a summary and the next lesson. A step has a stable id (`step-01`), one action, the interfaces that support it,
   and, where it has one, the App plan actions the fast replay runs (ADR-0060). A skill a lesson reuses is one step
   that names the home lesson.
3. **Cases, not copies.** A record names the catalogue case its start comes from and the files it uses; the inputs, the
   pins and the expected values stay in the case record (ADR-0080). A result check quotes the value it expects and
   says where it comes from.
4. **Generated pages.** `tools/docs/lesson_pages.py` checks every record (unique ids, steps numbered in order,
   prerequisites and next lessons that exist, a section that lists the lesson) and writes the App, Python and CLI
   pages of a lesson with the same headings and the same step anchors, a step one interface lacks marked as such. It
   writes the App plan of a lesson's replayable steps and counts the words of its App page for the timing model.
   Every generated App card includes a string `target`. It is empty when the card uses no App control, so the
   card has no arrow or outline.
   Mark lessons that teach the built-in assistant with `requires_assistant: true`. The App catalogue offers
   those lessons on builds with the assistant.
   A card that reads a completed fit can declare `expectChi2`. Replay checks Success and the displayed
   reduced chi-square when the result card appears, including on the final card.
   When a lesson starts from a published saved project, replay clicks the same Open project folder menu
   entry as the learner and supplies the isolated copy to the chooser's acceptance path. The App must
   open a fresh project at that card before replay can report completion.
   The dev replay takes the App lesson list from the sections and requires every ordinary lesson to
   reach each of its generated cards in order. Lessons about the assistant require recorded exchanges
   and live release receipts.
   The App replay can reopen an outside assistant's saved project with `--outside-assistant-project`
   to check the folder selection and fit shown in lesson 7.3.
   The dev runner exercises these lessons through the built-in App cards and requires every card and every
   numerical checkpoint in the recorded order. Card geometry is checked in the separate inspection walk.
   A Command line lesson can add `cli_verify` to check its saved result after the ordered commands. The
   CLI runner and the published Result section use the same check.
   `docs/user/lessons/execution.yml` lists the executable and reading-only steps of each Command
   line lesson independently of their shell blocks. Replay refuses a missing or unexpected
   command before it changes the work directory. Every Command line lesson needs a saved
   result verifier or expected output at a named step. Executed notebooks also compare observed
   output with the lesson's Result at named steps. The App inventory names typed card checks
   or identifies the routes that require an inspector's observation.
   The website build (`website/render_lessons.py`) publishes them under each interface's Tutorials as the
   Learning path: the App and Command line pages from the records, a file written by a heredoc shown as that file
   in an Edi block, and the Python page rendered from the lesson's notebook as run by `pixi run lessons-run`,
   with its download. The published build refuses a lesson notebook that was not run.
5. **Unreleased features.** A lesson for a feature not yet released is written like the others, and ships only once its
   replay and notebook pass on the release build; until then the index leaves it out.

A lesson that continues from a saved fitted result may name a published project archive in
`start.prepared`. Learners open the result they saved in the prerequisite lesson. The prepared archive
gives learners who changed computers the same fitted state. A fresh replay unpacks the archive in its
isolated working directory, then follows the lesson without repeating the prerequisite fit. The archive
includes the saved fit statistics and the project files needed to open it.

Before publication the lesson runner installs the qualified wheel for the exact release commit in a fresh
environment, then runs the full notebook set in that environment. When Pages publishes lesson notebooks,
it runs them with the current stable wheel first. The downloaded notebook installs that same version
and checks its build commit. An already installed version is kept. If it differs, the notebook asks for
a fresh kernel. The execution metadata records whether the run used a source build, the candidate wheel
or the released wheel. Public Pages require the released-wheel receipt.

The docs list the lessons in one table, written from the records by `website/render_lessons.py`: the lesson, its level,
the interfaces that open it and its topic, which is its section's title. The table has filters for level, interface and
topic and a text search, and shows every row without JavaScript. The Application, Python and Command line pages show
the same table with only their own lessons. Its chips are tags of `app/examples/tags.json`, so a new section or level
needs its tag there, and the site build refuses one without.

## Consequences

- The Tutorials list in the app and the docs index come from the same sections file (ADR-0064).
- A case can serve several lessons and a lesson can start from an authored state (ADR-0048).
- The App plans a built-in tutorial runs come from the records (ADR-0082).
- The fast replay (ADR-0060) runs every lesson's App steps; the timing model sizes each lesson from its replay and its
  page's words.

- The checked timing table covers the App cards of every lesson and tour, including the learner's Next clicks, result
  reading and ungated chart gestures. Pointing between observed targets uses their measured window rectangles. Other
  pointer moves use the planning estimate. Only a matching executed notebook fit cell contributes an estimated wait.
  The table reports how much of the geometry is measured and how many fits have no wait measurement.
- Until a human run calibrates the model, the time stays in the measurement table. The timing check regenerates
  the table from the current records, rejects stale rows and requires a reason for every lesson outside 10–25 minutes.
