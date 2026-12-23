# 0101. Issue labels for edi's agent flow

- **Status:** Accepted
- **Date:** 2026-11-23, amended 2026-11-27 (the owner's three priorities and colours by importance of 2026-11-25)
- **Implementation:** 🟢 The labels below exist in `enhantica/edi` and `enhantica/edi-feedback` with the names and
  colours below; the feedback service adds the placeholders to each issue it files. The release plan and the label
  check read the names below and, for 30 days after the labels are renamed, the names they had before (`[group] name`).
  edi's issue forms (`.github/ISSUE_TEMPLATE`) set labels of the E rows only, which `tools/checks/issue_forms.py` checks
  in `pixi run lint`; its `--live` option compares the E rows with the labels of `enhantica/edi`
- **Priority:** Medium

## Context

edi is developed by agents. Issues arrive from the feedback service (ADR-0063) in the private `enhantica/edi-feedback`
repository; a triage agent labels them and files the public ones in `enhantica/edi`; the owner selects the work;
development tasks implement it on one branch per task, merged as a squash by the merge guard. There is no develop branch and
no outside contributor yet. Releases are planned from pull-request labels (`tools/release/plan.py`, checked by
`.github/workflows/labels.yml` and used by `release-plan.yml`).

The EasyScience projects share one label system (easyscience/.github discussion #33, extended by #49), which
easyscience/diffraction-lib carries. Its groups and words are kept where edi's flow reads them; the colours are edi's own
(decision 3). Each label here answers one question: does the triage agent, the owner or the release plan read it? A label
nobody reads is dropped. The set is closed: the triage agent chooses only from the labels below, by the rule given for
each.

## Decision

1. **The queue.** The feedback service gives every issue it files `⚠️ scope needed` and `⚠️ priority needed`; a public
   issue filed in `enhantica/edi` starts with them too, except that its bug and feature forms set `🐞 bug` and
   `✨ enhancement` in place of `⚠️ scope needed`. A question form sets both placeholders: `❓ question` asks the
   reporter for more and is not a form's label. Blank issues are off, so an issue opened on GitHub's page starts from a form.
   These two labels are the triage agent's queue: it replaces each with exactly one real label of the same group, or
   with `🤔 needs owner decision` when the rules below do not settle it.
2. **The labels and their rules.** In `enhantica/edi` (E) and `enhantica/edi-feedback` (F):

| Group | Label | Colour | Repos | Read by | Rule (when the triage agent sets it) |
| --- | --- | --- | --- | --- | --- |
| scope | `🐞 bug` | `C81E2B` | E F | release plan (Fixed), owner | Shipped behaviour is wrong: a crash, a wrong result, a refusal of valid input, a broken control. |
| scope | `✨ enhancement` | `E8747C` | E F | release plan (Added), owner | A new feature or a change of what an existing feature does. |
| scope | `📘 documentation` | `F2A3A8` | E F | release plan (Changed) | Only documentation, tutorials or the website text change. |
| scope | `🧹 maintenance` | `F8CDD0` | E F | release plan (Changed) | Code, build, CI or tooling change with no change of behaviour a user sees. |
| scope | `💥 significant` | `D9444F` | E F | release plan (Added), owner | Breaks saved projects, the Python API or the CLI, so users must act. Set only with the owner's word. |
| scope | `⚠️ scope needed` | `FBE3E5` | E F | triage queue | Set by the service or when filing; removed when a real scope is chosen. |
| priority | `🔴 high` | `F5B800` | E F | owner | Data loss, a crash, an installer that fails, a security problem, or a main workflow that fails or gives wrong results with no workaround. |
| priority | `🟠 medium` | `FAD24D` | E F | owner | A defect with a workaround, or a requested improvement of a used feature. |
| priority | `🟡 low` | `FDEBA8` | E F | owner | An idea, a cosmetic defect or wording. |
| priority | `⚠️ priority needed` | `FFF7DC` | E F | triage queue | Set by the service or when filing; removed when a real priority is chosen. |
| status | `🤔 needs owner decision` | `C4B5FD` | E F | owner | Triage cannot choose the scope or priority from the rules, or the request needs a product decision (whether to do it at all). Removed when the owner decides. |
| maintainer | `👯 duplicate` | `6E7781` | E F | triage agent | The same request or defect already has an issue: link it and close this one. |
| maintainer | `🚫 invalid` | `8C959F` | E F | triage agent, owner | Not a request or defect of edi (spam, a test message, another program's problem). |
| maintainer | `❓ question` | `AFB8C1` | E F | triage agent | More information from the reporter is needed before it can be triaged. |
| maintainer | `🙅 wontfix` | `D0D7DE` | E F | owner | The owner decided not to do it. Never set by triage alone. |
| interface | `🖥️ desktop`, `🌐 web`, `🐍 py`, `⌨️ cli`, `📦 cli-py` | `2F7DD1`, `5E9FE0`, `B5D8F7`, `8DBCEC`, `A3C9F0` | E | release plan, owner | Which interfaces the change reaches: desktop app, web app, Python package, command line, command line through Python. One or more on every pull request and public issue. |
| interface | `🪟 app` | `1667C0` | E | release plan, owner | The desktop and the web app together. The release plan reads it as those two labels. |
| interface | `🌍 all` | `0B5CAD` | E | release plan, owner | Every interface. The release plan reads it as all five labels. |
| bot | `🚀 release` | `A78BFA` | E | release plan | Only the release pull request, and alone: the release plan and the label check refuse it beside another label. |
| source | `🙋 user` | `0F766E` | E | owner | Filed from feedback whose origin is `🙋 user`. |
| source | `🔧 maintainer` | `5BB5AB` | E | owner | Filed from feedback whose origin is `🔧 maintainer`, or filed by the owner. |
| source | `🤖 agent` | `BFE5E0` | E | owner | Found by an agent while working on a development task. |
| source | `🌙 nightly` | `DDD6FE` | E | owner | The one open issue "Nightly CI is red on main", kept by hand (rule 5). |
| status | `✅ in dev` | `C4B5FD` | E | users, owner | The change is on `dev` and comes with the next release. Set and removed on open issues by the maintainers' board tool, from the board's Status column (In dev or In main); never by hand. |
| status | `🚧 in progress` | `7C3AED` | E | nobody | No longer set: the board's In progress column says a task is working on the issue (rule 4). Kept while the owner decides whether to delete it. |
| source | `🔧 maintainer`, `🙋 user` | `5BB5AB`, `0F766E` | F | triage agent | The origin: the message's contact is the maintainer (or an agent's test), or anyone else. |
| status | `✉️ can reply` | `5B21B6` | F | owner | The sender left an e-mail address: reply when the report is answered. |
| none | `survey`, `event:<event>` | `C5DEF5`, `C5DEF5` | F | survey tools | Set by the service on survey answers; `tools/survey-summary.mjs` lists issues by `survey`. |
| none | `likes` | `C5DEF5` | F | owner | Answers to the app's likes prompt (kind `likes`), when the service files them. |

3. **Names and colours.** A label is an emoji, one space and its text, with no group name: the colour tells the group.
   Each group has one hue, and a label is darker the more it matters: red is the scope, yellow the priority, blue the
   interface, teal the source, grey the maintainer's answer, and purple the status, the bot's `🚀 release` and
   `🌙 nightly`. The table gives each label's colour as GitHub stores it; edi-feedback's survey and likes labels stay
   light blue. Every name is unique in its repository, so the two placeholders differ in their text. GitHub and the
   release plan compare names whole, never by a part of them: the release plan holds the list of names with their groups
   and colours and refuses a pull request with any other label. Each emoji has one exact form: `🖥️` (desktop), `⌨️`
   (cli), `✉️` (can reply) and `⚠️` (the placeholders) end with the variation selector U+FE0F, the others have none.
   `🪟 app` and `🌍 all` are short for several interfaces: the release plan replaces them with those, and overlapping
   labels are accepted and name each one once.
4. **In progress (amended 2026-11-27).** The edi project board (https://github.com/orgs/enhantica/projects/1) shows
   which task owns an issue. When a development task starts, a maintainer moves every edi issue the task owns to the
   board's In progress column. When the task's pull request merges, the maintainer checks each issue against the merged
   code and moves it: a done issue to Merged; a partly done one, or one another task now owns, back to Planned or to that
   task's column, never to Merged. An issue a task stops or drops goes back to Planned. No label marks the work;
   `🚧 in progress` is no longer set.
5. **The nightly run.** There is at most one open issue for a red nightly run on `main`, "Nightly CI is red on main", with
   `🌙 nightly`, a scope and a priority. A maintainer keeps it by hand: it names the failures that are real, is updated
   instead of filing another, and is closed when a nightly run on `main` passes. Nothing files, updates or closes it
   automatically.
6. **New labels.** An agent chooses only from this list. It never creates, renames, recolours or deletes a label without
   the owner's decision, and a change of the list changes this record.
7. **Dropped**, each carried by no issue or pull request when it went: `[maintainer] good first issue` and
   `[maintainer] help wanted` (there are no newcomers to point at; agents and the owner select work), `[bot] backmerge`
   (edi has no develop branch; the release plan no longer reads it), `[bot] release` and `[bot] backmerge` in
   edi-feedback (no pull requests there), and the `[area]` group, which nothing reads (the release plan uses
   the interface; work is selected by issue). The `[task]` group, which needed a new label for every task, is dropped too:
   the board's columns replace it (rule 4). On 2026-11-25 the owner deleted `🔥 highest`, never used, and `⚪ lowest`, whose two
   issues became `🟡 low`: three priorities are enough, and a crash or data loss is `🔴 high`. The same day edi-feedback's
   form types `question`, `idea`, `problem` and `feedback` went once every issue had a scope, and its `🔧 owner` became
   `🔧 maintainer`, as in edi.

## Consequences

- An agent can triage without judgement calls outside the rules, and the owner's queue is one label.
- The board shows whether an issue is being worked on, and a public issue shows whether a user, the maintainer, an agent
  or the nightly run raised it.

## Alternatives considered

| Alternative | Verdict |
| --- | --- |
| Copy the EasyScience set unchanged | Rejected: several labels serve human contributors or a develop branch edi does not have, and it lacks the owner's queue, the source and the work in progress. |
| Keep the group in the name (`[scope] 🐞 bug`) | Rejected by the owner: the colour says the group. |
| Keep the form's type as the only feedback label | Rejected: it says what the user chose, not impact or urgency. |
| An `[area]` group (engine, fitting, assistant, installer) | Rejected for now: nothing reads it; the interface already places an issue. |
| Five priorities, with `🔥 highest` and `⚪ lowest` | Rejected by the owner on 2026-11-25: the first was never used and the second was on two issues. |
