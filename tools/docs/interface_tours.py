#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Write the app's three tours from the app's own layout, in the order the app shows things.

    python tools/docs/interface_tours.py           # write app/tutorials/tour*.json
    python tools/docs/interface_tours.py --check   # refuse tours that differ or leave a group out

The order comes from tools/docs/tour-layout.json, which the demo driver's `layout:<page>` action
records from the running app (each page's main-view tabs left to right, its sidebar tabs left to
right, and each tab's groups top to bottom), never from a hand-kept list. The words come
from app/tutorials/tour-texts.json, keyed `<page>|<objectName>`.

- Getting around (tour.json): the workflow tabs, the main view and its charts, the status
  bar, the sidebar's Main and Extra tabs on every page, and the report's Save report button.
- Sidebar in depth (tour-sidebar.json): the Info, Text, Tools and Settings tabs on every
  page, each group in turn, and each empty tab with where its kind of control is instead.
- Preferences and the assistant (tour-preferences.json): the Preferences dialog opened on
  its tabs, the tooltip switch, the AI assistant, and where help is.

Each ends by naming the next.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TUTORIALS = ROOT / "app/tutorials"
LAYOUT = ROOT / "tools/docs/tour-layout.json"
TEXTS = TUTORIALS / "tour-texts.json"
TUTORIALS_MENU = "**Home \u203a Tutorials**"
TOURS = {
    "getting-around": TUTORIALS / "tour.json",
    "sidebar": TUTORIALS / "tour-sidebar.json",
    "preferences": TUTORIALS / "tour-preferences.json",
}
# The chart each Analysis main-view tab shows: its card points at the chart, the tab opened first.
CHARTS = {
    "mainArea.tab.structure": "structure.view",
    "mainArea.tab.pattern": "chart.view.main",
    "mainArea.tab.measCalc": "measCalc.chart",
    "mainArea.tab.correlations": "correlations",
}
CHART_LABELS = {
    "structure.view": "Structure",
    "chart.view.main": "Pattern",
    "measCalc.chart": "Meas vs calc",
    "correlations": "Correlations",
}
# The plot area each of those charts draws in, without its toolbar: what the card points at.
PLOTS = {
    "structure.view": "structure.view.plot",
    "chart.view.main": "chart.view.main",
    "measCalc.chart": "measCalc.points",
    "correlations": "correlations.grid",
}
TAB_NAMES = {
    "sideBar.tab.basic": ("basic", "Main"),
    "sideBar.tab.extras": ("extras", "Extra"),
    "sideBar.tab.info": ("info", "Info"),
    "sideBar.tab.text": ("text", "Text"),
    "sideBar.tab.tools": ("tools", "Tools"),
    "sideBar.tab.settings": ("settings", "Settings"),
}
# A control off the Main and Extra tabs that the first tour still points at, after a page's tabs:
# the report's Save report button, on its Tools tab.
CONTROLS = {"report": [("report.save", "tools")]}
# The status bar's items, left to right after the project, that its card names.
STATUS_ITEMS = [
    "statusBar.warnings",
    "statusBar.structures",
    "statusBar.experiments",
    "statusBar.calculator",
    "statusBar.minimizer",
    "statusBar.parameters",
    "statusBar.fit.button",
]
HOME_BAR = [
    "appBar.workflow",
    "appBar.button.save",
    "appBar.button.undo",
    "appBar.button.reset",
]


class Words:
    """The tour texts, noting each key asked for that has none."""

    def __init__(self, texts: dict) -> None:
        self.texts = texts
        self.missing: list[str] = []

    def get(self, *keys: str) -> dict:
        for key in keys:
            if key in self.texts:
                return dict(self.texts[key])
        self.missing.append(keys[0])
        return {"title": keys[0], "text": keys[0]}

    def optional(self, key: str) -> str:
        """A text a card may add, or nothing."""
        return self.texts.get(key, {}).get("text", "")


def card(words: Words, page: str, target: str, *keys: str, **extra: object) -> dict:
    found = words.get(*(keys or (f"{page}|{target}",)))
    return {
        "title": found["title"],
        "text": found["text"],
        "page": page,
        "target": target,
        **extra,
    }


def join(titles: list[str]) -> str:
    return (
        titles[0] if len(titles) == 1 else ", ".join(titles[:-1]) + " and " + titles[-1]
    )


def group_key(page: str, tab: str, group: str) -> list[str]:
    # A group shown on two tabs (Peak profile on Main, its cutoff on Extra) has a text per tab.
    return [f"{page}|{group}#{TAB_NAMES[tab][0]}", f"{page}|{group}"]


def fit_steps(words: Words, tour: str = "") -> list[dict]:
    # A tour with its own reason to fit says so in its own words (`<tour>|<target>`).
    def keys(target: str) -> list[str]:
        return (
            [f"{tour}|{target}", f"analysis|{target}"]
            if tour
            else [f"analysis|{target}"]
        )

    return [
        card(
            words,
            "analysis",
            "statusBar.fit.button",
            *keys("statusBar.fit.button"),
            check="fit-done",
        ),
        card(
            words,
            "analysis",
            "fit.results.ok",
            *keys("fit.results.ok"),
            check="results-closed",
        ),
    ]


def open_page(words: Words, page: str, coming_from: str, tour: str = "") -> dict:
    # Shown on the page the learner is leaving, so opening the next one is still to do.
    keys = [f"{tour}|appBar.tab.{page}"] if tour else []
    found = card(
        words,
        page,
        f"appBar.tab.{page}",
        *keys,
        f"{page}|appBar.tab.{page}",
        check=f"page:{page}",
    )
    found["page"] = coming_from
    return found


def tab_text(label: str, text: str) -> str:
    # "On the **Info** tab: The symmetry operators...": one capital after the colon, whatever
    # the text starts with.
    return f"On the **{label}** tab: {text[:1].upper()}{text[1:]}"


def ending(page: str, text: str, target: str = "appBar.tab.home") -> dict:
    # The next tour is in Tutorials on Home, so the last card points at Home.
    return {"title": "End of the tour", "text": text, "page": page, "target": target}


def getting_around(layout: dict, words: Words) -> list[dict]:
    # Home first, then Start, which opens Project with the tour's example; the app bar's
    # project buttons are shown there, where the learner can see what they act on.
    home = [card(words, "home", t) for t in ("appBar.workflow", "appBar.tab.home")]
    home.append(card(words, "home", "home.start", check="page:project"))
    pages = [{"page": "home", "steps": home}]
    previous = "home"
    for entry in layout["layout"]:
        page = entry["page"]
        steps = [] if page == "project" else [open_page(words, page, previous)]
        previous = page
        if page == "analysis":
            # The status bar as a whole, then the fit it starts; the card leaves every item clear.
            steps.append(
                card(
                    words,
                    page,
                    "statusBar.project",
                    "analysis|statusBar",
                    reads=STATUS_ITEMS,
                )
            )
            steps += fit_steps(words)
        active = {
            "structure": "mainArea.tab.structure",
            "experiment": "mainArea.tab.pattern",
            "analysis": "mainArea.tab.pattern",
        }.get(page)
        for tab in entry["mainTabs"]:
            if tab not in CHARTS:
                steps.append(card(words, page, tab, open=True))
                continue
            plot = card(
                words,
                page,
                PLOTS[CHARTS[tab]],
                f"{page}|{CHARTS[tab]}",
                f"{page}|{tab}",
            )
            if tab != active:
                label = CHART_LABELS[CHARTS[tab]]
                steps.append(
                    {
                        "title": f"Open {label}",
                        "text": f"Click **{label}** in the main view.",
                        "page": page,
                        "target": tab,
                        "check": f"open:{tab}",
                    }
                )
            steps.append(plot)
            active = tab
        if page == "analysis":
            # The tour's single dataset has no scan chart to point at.
            steps.append(card(words, page, "", "analysis|scanViews"))
        if page == "project":
            steps += [card(words, page, t, f"home|{t}") for t in HOME_BAR[1:]]
        for side in entry["sideTabs"]:
            name, label = TAB_NAMES[side["tab"]]
            if name not in {"basic", "extras"} or not side["groups"]:
                continue
            titles = [
                words.get(*group_key(page, side["tab"], g))["title"]
                for g in side["groups"]
            ]
            # A tab's groups by name, then where to learn more about the choices they hold, when
            # there is a text for it.
            more = words.optional(f"{page}|{side['tab']}#more")
            steps.append(
                {
                    "title": f"{label} tab",
                    "text": f"{label} holds {join(titles)}."
                    + (f" {more}" if more else ""),
                    "page": page,
                    "target": side["tab"],
                    "open": True,
                }
            )
        steps += [
            card(words, page, target, tab=tab) for target, tab in CONTROLS.get(page, [])
        ]
        pages.append({"page": page, "steps": steps})
    pages[-1]["steps"].append(
        ending(
            pages[-1]["page"],
            f"Next, the tour **Sidebar in depth** in {TUTORIALS_MENU} shows the Info, Text, "
            "Tools and Settings tabs of every page.",
        )
    )
    return pages


def sidebar(layout: dict, words: Words) -> list[dict]:
    pages = []
    previous = "home"
    for entry in layout["layout"]:
        page = entry["page"]
        steps = [open_page(words, page, previous, "sidebar")]
        previous = page
        if page == "analysis":
            steps += fit_steps(words, "sidebar")
        for side in entry["sideTabs"]:
            name, label = TAB_NAMES[side["tab"]]
            if name in {"basic", "extras"}:
                continue
            if name == "text":
                steps.append(
                    card(words, page, side["tab"], "tabs|sideBar.tab.text", open=True)
                )
                continue
            if not side["groups"]:
                # An empty tab says so and where its kind of control is instead, so every tab of
                # every page is shown.
                steps.append(
                    card(
                        words,
                        page,
                        side["tab"],
                        f"{page}|{side['tab']}#empty",
                        open=True,
                    )
                )
                continue
            for index, group in enumerate(side["groups"]):
                found = card(
                    words, page, group, *group_key(page, side["tab"], group), tab=name
                )
                if index == 0:
                    found["text"] = tab_text(label, found["text"])
                steps.append(found)
        pages.append({"page": page, "steps": steps})
    pages[-1]["steps"].append(
        ending(
            pages[-1]["page"],
            f"Next, the tour **Preferences and the assistant** in {TUTORIALS_MENU} shows the "
            "app's preferences, the AI assistant and where to get help.",
        )
    )
    return pages


def preferences(words: Words) -> list[dict]:
    # The tour opens Preferences as its first card shows, so a setting is in view from the start,
    # and shows a setting on each tab it names; the app bar's tooltip switch and assistant stay
    # in view beside the dialog. A card over the dialog's dense tab bar would cover it at the
    # usual window size, so the card before a tab opens it on Next.
    steps = [
        card(words, "home", "appBar.button.preferences", open=True),
        card(
            words, "home", "preferences.colours", check="open:preferences.tab.interface"
        ),
        card(
            words,
            "home",
            "appBar.button.toolTips",
            check="open:preferences.tab.updates",
            reads=["preferences.toolTipLevel", "preferences.toolTipDelay"],
        ),
        card(
            words,
            "home",
            "preferences.checkUpdateNow",
            reads=["preferences.updateStatus"],
        ),
        card(words, "home", "preferences.tab.aiAssistance"),
        card(words, "home", "assistant.toggle"),
        card(words, "home", "preferences.ok", check="menu-closed:preferences.ok"),
        card(words, "home", "home.feedback", check="shown:feedback.cancel"),
        card(words, "home", "feedback.cancel", check="menu-closed:feedback.cancel"),
        card(words, "home", "home.documentation"),
    ]
    steps.append(
        ending(
            "home",
            "The cog reopens **Preferences**. For the learning path, open "
            f"{TUTORIALS_MENU} and choose **1.1. Open, save and find your way**.",
            target="home.tutorials",
        )
    )
    return [{"page": "home", "steps": steps}]


def build() -> tuple[dict[str, str], list[str]]:
    layout = json.loads(LAYOUT.read_text(encoding="utf-8"))
    words = Words(json.loads(TEXTS.read_text(encoding="utf-8")))
    tours = {
        "getting-around": getting_around(layout, words),
        "sidebar": sidebar(layout, words),
        "preferences": preferences(words),
    }
    problems = [f"no text for {key} in {TEXTS.name}" for key in words.missing]
    # Every group the app shows is in a tour: on Main or Extra by its tab, the others one by one.
    toured = {s.get("target") for t in tours.values() for p in t for s in p["steps"]}
    for entry in layout["layout"]:
        for side in entry["sideTabs"]:
            if TAB_NAMES[side["tab"]][0] in {"basic", "extras"}:
                continue
            problems += [
                f"{entry['page']} {group} is in no tour"
                for group in side["groups"]
                if group not in toured
            ]
    written = {
        name: json.dumps({"pages": pages}, indent=2, ensure_ascii=False) + "\n"
        for name, pages in tours.items()
    }
    return written, problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(argv)
    written, problems = build()
    for name, text in written.items():
        path = TOURS[name]
        if args.check:
            if not path.is_file() or path.read_text(encoding="utf-8") != text:
                problems.append(
                    f"{path.relative_to(ROOT)} differs from the layout and texts"
                )
        else:
            path.write_text(text, encoding="utf-8")
    for problem in problems:
        print(f"interface_tours: {problem}", file=sys.stderr)
    if not problems:
        steps = {
            n: sum(len(p["steps"]) for p in json.loads(t)["pages"])
            for n, t in written.items()
        }
        print(f"interface_tours: {steps}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
