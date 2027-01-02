// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import "../../Components/HomeSeasons.js" as Holidays
import "../../Components/JanuarySnow.js" as Snow
import "../../Components/JanuarySnowFrames.js" as SnowFrames

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Style as EaStyle

import edi.app

// The Home page (easydiffractionbeta Pages/Home/Page.qml, ported): the wordmark as the official logo lays it
// out and the version, composed as in About (WordmarkWithVersion), Start, and two columns of light links with icons:
// tutorials, documentation and what's new, then Help and feedback, How to cite and About.
Item {
    id: home

    // The wordmark the intro lands in (HomeIntro), and whether the intro is playing.
    readonly property Wordmark wordmark: wordmarkBlock.wordmark
    property bool introRunning: false
    // Whether the status bar shows on Home. The page keeps the bar's room below it either way, so without the bar
    // the visible page runs that much lower and the block moves down by half of it to stay centred.
    property bool statusBarShown: false
    // Shown: a visible window without focus still counts, a minimized one does not (ADR-0117).
    readonly property bool onHome: visible && EaGlobals.Vars.appBarCurrentIndex === 0 && Window.visibility !== Window.Minimized && Window.visibility !== Window.Hidden
    readonly property bool watchSeason: ApplicationInfo.homeIntroAllowed && onHome
    readonly property var ambienceComponents: ({
            "high-flakes": highFlakes
        })
    readonly property Component ambienceComponent: ambienceComponents[ambience] || null
    readonly property var idleDecorations: ({
            "cuff-flex": cuffFlex,
            "snow-bank": snowInFront
        })
    readonly property Component idleDecoration: idleDecorations[idleEffect] || null
    readonly property Component backDecoration: idleEffect === "snow-bank" ? snowBehind : null
    readonly property var januarySnow: Snow.januarySnow(SnowFrames.januarySnowFrames)
    property string ambience: ""
    property string idleEffect: ""

    function refreshSeason() {
        const season = Holidays.homeSeasons.forDay(ApplicationInfo.copenhagenCalendarDay());
        ambience = season ? season.ambience || "" : "";
        idleEffect = season ? season.idle || "" : "";
        seasonClock.interval = 60000 - Date.now() % 60000;
        seasonClock.restart();
    }

    onWatchSeasonChanged: {
        if (watchSeason)
            refreshSeason();
        else
            seasonClock.stop();
    }

    // In the browser the start page's intro lands the logo where this wordmark lies (app/web/intro.js), so the page
    // fades out over the same logo instead of one that jumps; kept after Home is shown and after each resize.
    readonly property bool reportWordmark: Qt.platform.os === "wasm" && onHome && !introRunning
    onReportWordmarkChanged: {
        if (reportWordmark)
            wordmarkPlace.restart();
        else
            wordmarkPlace.stop();
    }
    Component.onCompleted: if (reportWordmark)
        wordmarkPlace.restart()
    onWidthChanged: if (reportWordmark)
        wordmarkPlace.restart()
    onHeightChanged: if (reportWordmark)
        wordmarkPlace.restart()
    Connections {
        target: home.reportWordmark ? home.Window.window : null

        function onWidthChanged() {
            wordmarkPlace.restart();
        }

        function onHeightChanged() {
            wordmarkPlace.restart();
        }
    }
    Timer {
        id: wordmarkPlace

        interval: 500
        onTriggered: {
            const at = home.wordmark.mapToItem(null, 0, 0);
            ApplicationInfo.storeHomeWordmark(at.x - home.Window.width / 2, at.y - home.Window.height / 2, home.wordmark.markDiameter);
        }
    }

    Timer {
        id: seasonClock

        onTriggered: home.refreshSeason()
    }

    // The idle spin: after 30 s on Home without input, the logo turns twice, and again after each further 30 s
    // (the owner, 2026-11-14). Always on, apart from demo and test runs, whose images stay still.
    Timer {
        id: idleWait

        interval: 30000
        running: home.watchSeason && !home.introRunning
        repeat: true
        onTriggered: home.wordmark.spin()
    }
    Connections {
        target: ApplicationInfo
        function onUserInput() {
            if (idleWait.running)
                idleWait.restart();
        }
    }

    Loader {
        anchors.fill: parent
        active: home.watchSeason && home.ambienceComponent !== null
        visible: active && !home.introRunning
        sourceComponent: home.ambienceComponent
    }

    Component {
        id: highFlakes

        HomeSnow {
            homeContent: homeColumn
            falling: home.watchSeason && !home.introRunning
        }
    }

    Component {
        id: cuffFlex

        DecemberIdleHat {
            diameter: home.wordmark.markDiameter
            cycleElapsed: home.wordmark.idleCycleElapsed
        }
    }

    Component {
        id: snowInFront

        JanuarySnowLayer {
            diameter: home.wordmark.markDiameter
            snow: home.januarySnow
            front: true
            turnElapsed: home.wordmark.idleCycleElapsed
            turnDuration: home.wordmark.idleCycleDuration
        }
    }

    Component {
        id: snowBehind

        JanuarySnowLayer {
            diameter: home.wordmark.markDiameter
            snow: home.januarySnow
            front: false
        }
    }

    Column {
        id: homeColumn

        anchors.centerIn: parent
        anchors.verticalCenterOffset: home.statusBarShown ? 0 : EaStyle.Sizes.statusBarHeight / 2

        WordmarkWithVersion {
            id: wordmarkBlock
            anchors.horizontalCenter: parent.horizontalCenter
            versionObjectName: "home.version"
            // A decoration is part of the wordmark even as the page slides out of view.
            idleDecoration: home.idleDecoration
            backDecoration: home.backDecoration
        }

        Item {
            width: 1
            height: AppSizes.homeBlockSpacer
        }

        EaElements.SideBarButton {
            objectName: "home.start"
            anchors.horizontalCenter: parent.horizontalCenter
            fontIcon: "ed:start"
            text: qsTr("Start")
            onClicked: AppState.open(AppState.Page.Project)
        }

        Item {
            width: 1
            height: AppSizes.homeBlockSpacer
        }

        // Two columns of four links, left-aligned, each with its icon: using the app, and talking to the developers
        // (owner, 2026-11-17).
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: AppSizes.homeLinkColumnsSpacing

            Column {
                objectName: "home.learn"
                spacing: AppSizes.homeLinkSpacing

                IconLink {
                    objectName: "home.tutorials"
                    fontIcon: "ed:tutorials"
                    text: qsTr("Tutorials")
                    onClicked: tutorialsDialog.open()
                }
                // A web page: the icon says it opens outside the app.
                IconLink {
                    objectName: "home.documentation"
                    fontIcon: "ed:external-link"
                    text: qsTr("Documentation")
                    onClicked: Qt.openUrlExternally(ApplicationInfo.docsUrl)
                }
                IconLink {
                    objectName: "home.changes"
                    fontIcon: "ed:whats-new"
                    text: qsTr("What's new")
                    onClicked: AppState.whatsNewRequested()
                }
                IconLink {
                    objectName: "home.cite"
                    fontIcon: "ed:how-to-cite"
                    text: qsTr("How to cite")
                    onClicked: citationDialog.open()
                }
            }

            Column {
                objectName: "home.contact"
                spacing: AppSizes.homeLinkSpacing

                IconLink {
                    objectName: "home.feedback"
                    fontIcon: "ed:feedback"
                    text: qsTr("Help and feedback")
                    onClicked: AppState.feedbackRequested("feedback", "")
                }
                // The likes bar on demand, whatever its timing rule.
                IconLink {
                    objectName: "home.likes"
                    fontIcon: "ed:enjoying-easydiffraction"
                    text: qsTr("Enjoying %1?").arg(ApplicationInfo.name)
                    onClicked: AppState.likesRequested()
                }
                IconLink {
                    objectName: "home.survey"
                    fontIcon: "ed:external-link"
                    text: qsTr("Take the user survey")
                    ToolTip.text: qsTr("About 10–15 minutes")
                    onClicked: Qt.openUrlExternally(ApplicationInfo.docsUrl + "about/survey/")
                }
                IconLink {
                    objectName: "home.about"
                    fontIcon: "ed:info"
                    text: qsTr("About %1").arg(ApplicationInfo.name)
                    onClicked: EaGlobals.Vars.showAppAboutDialog = true
                }
            }
        }
    }

    CitationDialog {
        id: citationDialog
    }
    TutorialsDialog {
        id: tutorialsDialog
    }
    AboutDialog {}
}
