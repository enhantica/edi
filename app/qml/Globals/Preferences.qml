// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick
import QtCore

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals

import edi.app

// edi's application preferences (edi ADR-0017 §12), shown by edi's own dialog (AppPreferencesDialog) in
// place of the base's: the base's dialog offers no way to hide or add a row, and edi changes several. The
// values persist in the app's settings file (the base's Settings mechanism, `EaGlobals.Vars.settingsFile`;
// a demo or test run has its own fresh file) under edi's own category, and `apply` hands them to the base
// once the window is complete — after the base's hidden dialog has loaded its own, older keys, so edi's win.
// Unavailable zoom and language controls keep their defaults. Update availability is independent
// of the optional notification setting (ADR-0072).
QtObject {
    id: preferences

    property bool dialogShown: false
    property string iconStyle: "ed-solid"

    function setIconStyle(style) {
        iconStyle = style;
        appearanceSettings.sync();
        ApplicationInfo.storeSettings();
    }

    property Binding sharedIconStyle: Binding {
        target: EaStyle.Fonts
        property: "iconStyle"
        value: EaStyle.Fonts.iconStyles.includes(preferences.iconStyle) ? preferences.iconStyle : "ed-solid"
    }
    // The tab the dialog shows when it next opens, by name ("performance"); empty keeps the last one.
    property string dialogTab: ""
    property bool assistantShown: false
    property bool assistantCopyTechnicalDetails: false
    property real assistantWidth: AppSizes.assistantDefaultWidth
    // The language voice input recognises: "detect", or a code from VoiceInput.languages (edi ADR-0107). English
    // until set: detection heard English as another language. A saved choice keeps its value.
    property string assistantSpeechLanguage: "en"

    // Tooltips: the level, "All", "Important" or "Off", and how long the pointer rests on a control before one opens, in
    // ms, read from the settings file once it is loaded. With no level stored, the on/off flag stored before levels
    // decides it: off is Off, on or unset Important; that flag itself is kept as it was.
    property bool toolTips: true
    property string toolTipLevel: "Important"
    property int toolTipDelay: 1000
    // The level the app bar's switch turns back on: the last one that was not Off.
    property string toolTipLastLevel: "Important"
    property bool toolTipsLoaded: false
    function loadToolTips() {
        const level = String(settings.value("toolTipLevel", ""));
        toolTipLevel = ["All", "Important", "Off"].includes(level) ? level : toolTips ? "Important" : "Off";
        toolTipDelay = Number(settings.value("toolTipDelay", 1000));
        const last = String(settings.value("toolTipLastLevel", "Important"));
        toolTipLastLevel = last === "All" ? "All" : "Important";
        toolTipsLoaded = true;
    }
    // A choice is written at once, so a window opened next, or the next start, finds it; in the browser it is also
    // copied to the page's storage at once, as a reload before the periodic copy would lose it.
    onToolTipLevelChanged: {
        if (!toolTipsLoaded)
            return;
        if (toolTipLevel !== "Off")
            toolTipLastLevel = toolTipLevel;
        settings.setValue("toolTipLevel", toolTipLevel);
        settings.setValue("toolTipLastLevel", toolTipLastLevel);
        settings.sync();
        ApplicationInfo.storeSettings();
    }
    onToolTipDelayChanged: {
        if (!toolTipsLoaded)
            return;
        settings.setValue("toolTipDelay", toolTipDelay);
        settings.sync();
        ApplicationInfo.storeSettings();
    }
    property bool autoCollapse: true
    // Whether loading measured data shows the popup of its options when it asks no essential value (edi ADR-0126); off,
    // the defaults apply silently. A missing wavelength or TOF conversion is asked either way.
    property bool askDataLoadOptions: true
    // The folder every Save image starts in, the last one an image was saved to; empty until then, when the
    // project's reports folder is the start (the owner, 2026-11-10).
    property string imageFolder: ""
    // What Save image puts behind a chart or the structure view: "transparent" (the default) or "chart", the chart's
    // own background colour (the owner, 2026-11-01).
    property string imageBackground: "transparent"
    // The sidebar groups kept open when another opens, by object name, separated by commas (the owner, 2026-11-10).
    property string pinnedGroups: ""
    // Where the workflow pages show their sidebar: "Right" (the default) or "Left" (WorkflowPage).
    property string sideBarSide: "Right"
    readonly property bool sideBarOnLeft: sideBarSide === "Left"
    // Cores for fitting (Performance): 0 is Auto, every core, else that many. Every calculation runs on them, and
    // each fit spends them by its mode (edi ADR-0116 decision 11). A machine's setting, never saved in a project;
    // stored under the key the thread count had.
    property int engineThreads: 0
    // The retired Parallel fits in a scan, read once to carry a saved count over to Cores for fitting.
    property int scanWorkers: 1
    property bool coresMigrated: false
    // The message level (Advanced; edi ADR-0062, owner record 2026-11-09): "Debug", "Info", "Warning" or "Error",
    // for the run log and for crysta's and edi's messages; errors always show.
    property string loggingLevel: "Warning"
    onLoggingLevelChanged: {
        RunLog.level = loggingLevel;
        ApplicationInfo.setMessageLevel(loggingLevel);
    }
    // Where Help and feedback posts (edi ADR-0063): the feedback service's `/feedback` address. Preferences no longer
    // show it; a user may set their own in the settings file, or clear it, which turns Send off.
    property string feedbackEndpoint: "https://edi-feedback.savanna-animas-0g.workers.dev/feedback"
    // What Help and feedback offers to send as the user's contact, each optional, kept for the next message.
    property string feedbackName: ""
    property string feedbackEmail: ""
    // Whether the app asks now and then whether EasyDiffraction is enjoyed (the likes bar); Don't ask again turns it
    // off and Preferences turns it back on (owner, 2026-11-17).
    property bool askLikes: true
    property bool surveyInvitation: true
    property string feedbackAffiliation: ""
    // The newest changelog date the user has seen in What's new (edi ADR-0067), empty before the first start.
    property string whatsNewSeen: ""
    property string whatsNewReleaseSeen: ""
    property string whatsNewPreviewSeen: ""
    property bool updateNotifications: true
    Component.onCompleted: {
        // The two retired settings become one, the larger of them; Auto, every core, is the largest.
        if (!coresMigrated) {
            if (engineThreads > 0 && scanWorkers > engineThreads)
                engineThreads = scanWorkers;
            coresMigrated = true;
        }
        RunLog.level = loggingLevel;
        ApplicationInfo.setMessageLevel(loggingLevel);
        loadToolTips();
        if (Qt.platform.os === "wasm") {
            introAnimation = ApplicationInfo.introAnimationStored();
            introAnimationRead = true;
        }
    }
    // How a followed scan redraws the pattern (Analysis, Settings; edi ADR-0029): FitViewModel.patternUpdates, 2 is
    // adaptive. The open project's fit takes it, whichever project is open.
    property int scanPatternUpdates: 2
    // Which rows the Analysis table adds on top of what a fit can free (Analysis, Settings; the owner, 2026-10-26): the
    // values this fit cannot determine by default, the setup values and those symmetry or a constraint sets on request
    // (the owner, 2026-10-27).
    property bool analysisShowNotMeasured: true
    property bool analysisShowBySymmetry: false
    property bool analysisShowByConstraint: false
    property bool analysisShowFixedSettings: false
    // Whether the Experiment page's reflection table adds each reflection's sizes and strain (Experiment, Settings).
    property bool experimentReflectionSizes: false
    // Whether a finished fit opens its results window (Interface). Off, the status bar's fit status
    // still opens it.
    property bool showFitResults: true
    // How the Stacked view draws its lines (Performance; edi ADR-0041): "auto" (the default) on the GPU when Qt draws with
    // one and painted without (RenderingInfo), "gpu" or "software" whatever was detected.
    property string scanRenderer: "auto"
    // How a new project writes values with a standard uncertainty: "iucr_19" or "iucr_99". A project keeps its
    // own; this only starts a new one.
    property string newProjectSuRule: "iucr_99"
    // The figure palette of experiments and structures (data/palettes, edi ADR-0038): a palette's token, "main" (the
    // default) or "colourBlindSafe" (ApplicationInfo.colourSchemes); a stored earlier palette reads as its nearest new one
    // (ApplicationInfo.colourSchemeOrDefault). Every chart, legend, icon and report the app draws follows it, a report
    // in its light colours, the Stacked view too (edi ADR-0084). The Map's colours are scanMapColours.
    property string colourScheme: "main"
    // How the structure view colours the magnetic moment arrows: "atom", "greyed" (the default) or "single" (edi ADR-0078).
    property string momentColours: "greyed"
    // The Home page's intro at start (Appearance, General, "Intro animation"; the owner, 2026-11-14). Never in a demo
    // or test run (ApplicationInfo.homeIntroAllowed), so their images stay still.
    property bool introAnimation: true
    // In the browser the start page plays the intro instead of the app, so the app never does; the choice is the
    // page's stored one (ApplicationInfo.introAnimationStored), read with the other settings and written back.
    readonly property bool introAnimationOn: introAnimation && ApplicationInfo.homeIntroAllowed && Qt.platform.os !== "wasm"
    property bool introAnimationRead: false
    onIntroAnimationChanged: if (Qt.platform.os === "wasm" && introAnimationRead)
        ApplicationInfo.storeIntroAnimation(introAnimation)
    // The patterns' palette stored before the one palette (the owner, 2026-10-22, until 2026-10-26): read once into
    // colourScheme, then cleared, so a choice made there carries over.
    property string patternColourScheme: ""
    // Whether a new project's HTML reports load their chart libraries ("online", the default) or embed them
    // ("embedded"): its `_report.html_offline` (edi ADR-0036 §7). A project keeps its own; this only starts a new one.
    property string newReportLibraries: "online"

    // ADR-0031 §5: every preference back to its default, as Preferences' Reset does; the open project is untouched.
    function resetToDefaults() {
        ApplicationInfo.resetPreferences();
    }

    property Settings settings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Edi.Preferences"
        property alias toolTips: preferences.toolTips
        property alias autoCollapse: preferences.autoCollapse
        property alias askDataLoadOptions: preferences.askDataLoadOptions
        property alias sideBarSide: preferences.sideBarSide
        property alias imageFolder: preferences.imageFolder
        property alias imageBackground: preferences.imageBackground
        property alias pinnedGroups: preferences.pinnedGroups
    }

    property Settings feedbackSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Feedback"
        property alias name: preferences.feedbackName
        property alias email: preferences.feedbackEmail
        property alias affiliation: preferences.feedbackAffiliation
        property alias askLikes: preferences.askLikes
        property alias surveyInvitation: preferences.surveyInvitation
    }

    property Settings whatsNewSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "WhatsNew"
        property alias seen: preferences.whatsNewSeen
        property alias releaseSeen: preferences.whatsNewReleaseSeen
        property alias previewSeen: preferences.whatsNewPreviewSeen
    }

    // ADR-0031: the Appearance tab's colour scheme, and the Projects tab's defaults for new projects.
    property Settings updateSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Updates"
        property alias notifications: preferences.updateNotifications
    }

    property Settings appearanceSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Appearance"
        property alias colourScheme: preferences.colourScheme
        property alias iconStyle: preferences.iconStyle
        // After colourScheme: the settings load in this order, so the earlier patterns' choice wins once.
        property alias patternColourScheme: preferences.patternColourScheme
        property alias momentColours: preferences.momentColours
        property alias introAnimation: preferences.introAnimation
    }

    property Settings assistantSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Assistant"
        property alias width: preferences.assistantWidth
        property alias copyTechnicalDetails: preferences.assistantCopyTechnicalDetails
        property alias speechLanguage: preferences.assistantSpeechLanguage
    }

    property Settings projectsSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Projects"
        property alias newProjectSuRule: preferences.newProjectSuRule
        property alias newReportLibraries: preferences.newReportLibraries
    }

    // Also the Performance tab's two counts: the thread count was a Develop preference, and its key stays here so a
    // saved count carries over.
    property Settings developSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "develop"
        property alias engineThreads: preferences.engineThreads
        property alias scanWorkers: preferences.scanWorkers
        property alias coresMigrated: preferences.coresMigrated
        property alias loggingLevel: preferences.loggingLevel
        // Stored under a key no earlier build wrote: those saved an empty address, which would outrank the default.
        property alias feedbackAddress: preferences.feedbackEndpoint
    }

    // ADR-0031 §2: the one pattern chart's settings (every page shows the same chart): its y scale ("linear", "sqrt"
    // or "log"; the x axis is the project's), whether it draws each structure's curve over the background (the chart
    // toolbar's switch; on by default, the owner, 2026-10-21), the toolbar's legend and hover-coordinate switches and
    // its pointer mode ("zoom" or "pan"), and how a followed scan redraws.
    property string patternYScale: "linear"
    // The two pages' former names of the one y scale.
    property alias analysisYScale: preferences.patternYScale
    property alias experimentYScale: preferences.patternYScale
    property bool structureCurves: true
    property bool patternLegendShown: false
    property bool patternHoverShown: true
    // How the pattern charts draw the measured data: "band" (measured ± s.u., the default), "line", "points" or
    // "linePoints" (the owner, 2026-10-22).
    property string patternMeasuredStyle: "band"
    property string patternPointerMode: "zoom"
    // A scan's Map view (edi ADR-0041): its colour map (one of ApplicationInfo.scanColourMaps; Blue-Red by default).
    // The Map's direction is the project's (ScanViewModel.mapDirection); the Stacked view follows colourScheme.
    property string scanMapColours: "blue-red"
    // The Map's colour between datasets' rows: smooth, or stepped in bands (the owner, 2026-10-22).
    property bool scanMapSmooth: true
    // The Stacked colours reversed, last dataset first (the owner, 2026-10-22).
    property bool scanStackedReversed: false
    // The Stacked legend shown (its toolbar button; off by default, the owner, 2026-10-26).
    property bool scanStackedLegendShown: false
    // Every pattern chart shows only the included range (the toolbar's eraser button; edi ADR-0044).
    property bool chartIncludedOnly: false
    // Pattern, Stacked and the Map draw every curve with its background subtracted; off by default (the owner,
    // 2026-10-26).
    property bool chartSubtractBackground: false
    // A single crystal's chart plots F² (calc against meas) or F ("f_squared" or "f").
    property string singleCrystalQuantity: "f_squared"
    // A single crystal's chart: "comparison" (calc against meas), or the reflections on "q" or "sin_theta_over_lambda"
    // as a pattern (the owner, 2026-11-16); and that pattern's y, "f_squared" or "f", kept apart from the comparison's.
    property string singleCrystalXAxis: "q"
    property string singleCrystalPatternQuantity: "f_squared"
    // How its Pattern tab draws the reflections: the pattern chart's styles and "bars", the default (the owner,
    // 2026-11-16).
    property string singleCrystalMeasuredStyle: "bars"
    // Its Bars style as thin lines, one pixel wide at any zoom, instead of bars with a width on the axis.
    property bool singleCrystalThinBars: false
    // Every chart of several datasets (Stacked, single-crystal Stacked and the Map) draws the selected one on top and
    // fades the others to chartFadedOpacity; off, all are drawn alike and only the selection's label marks it (the
    // owner, 2026-10-24).
    property bool chartHighlightSelected: true
    readonly property real chartFadedOpacity: 0.3
    // A curve hidden by a click on a pattern chart's legend (the owner, 2026-10-25): "keep" the y range as it is, every
    // fit counting the hidden curve, or "fit" it once to the curves still shown, later fits counting only those.
    property string chartHiddenRange: "keep"
    // The sidebar's width (the owner, 2026-11-22; SideBarWidthButton): "auto" by the window's width, "full", a named
    // narrower width ("bounds", "values", "compact"), or "manual" at the width the user dragged its edge to.
    property string sideBarWidthMode: "auto"
    property int sideBarManualWidth: 0
    // Whether the sidebar shows beside the main view, and, in a window with room for one of them, instead of it
    // (AppState.sideShown; the owner, 2026-12-30).
    property bool sideBarBeside: true
    property bool sideBarInstead: false
    // The parameter table's width steps as last measured (from column types, the same for every
    // project): a chosen mode keeps its width before any project is open (the owner, 2026-11-22).
    property real sideBarStepBounds: 0
    property real sideBarStepValues: 0
    property real sideBarStepCompact: 0

    // What every page's Text tab shows (the owner, 2026-10-27): "editable", the categories the user sets, or
    // "everything", the measured data and the program's output too, read-only. One setting for every Text tab.
    property string textShow: "editable"

    property Settings textSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "TextTab"
        property alias show: preferences.textShow
    }

    property Settings chartSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Charts"
        property alias includedOnly: preferences.chartIncludedOnly
        property alias subtractBackground: preferences.chartSubtractBackground
        property alias singleCrystalQuantity: preferences.singleCrystalQuantity
        property alias singleCrystalXAxis: preferences.singleCrystalXAxis
        property alias singleCrystalPatternQuantity: preferences.singleCrystalPatternQuantity
        property alias singleCrystalThinBars: preferences.singleCrystalThinBars
        property alias singleCrystalMeasuredStyle: preferences.singleCrystalMeasuredStyle
        property alias highlightSelected: preferences.chartHighlightSelected
        property alias hiddenRange: preferences.chartHiddenRange
    }

    property Settings layoutSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Layout"
        property alias sideBarWidthMode: preferences.sideBarWidthMode
        property alias sideBarManualWidth: preferences.sideBarManualWidth
        property alias sideBarBeside: preferences.sideBarBeside
        property alias sideBarInstead: preferences.sideBarInstead
        property alias sideBarStepBounds: preferences.sideBarStepBounds
        property alias sideBarStepValues: preferences.sideBarStepValues
        property alias sideBarStepCompact: preferences.sideBarStepCompact
    }

    property Settings analysisSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Analysis"
        property alias scanPatternUpdates: preferences.scanPatternUpdates
        property alias showNotMeasured: preferences.analysisShowNotMeasured
        property alias showBySymmetry: preferences.analysisShowBySymmetry
        property alias showByConstraint: preferences.analysisShowByConstraint
        property alias showFixedSettings: preferences.analysisShowFixedSettings
        property alias showFitResults: preferences.showFitResults
    }

    property Settings experimentSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "Experiment"
        property alias reflectionSizes: preferences.experimentReflectionSizes
    }

    property Settings patternChartSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "PatternChart"
        property alias yScale: preferences.patternYScale
        property alias structureCurves: preferences.structureCurves
        property alias legendShown: preferences.patternLegendShown
        property alias hoverShown: preferences.patternHoverShown
        property alias measuredStyle: preferences.patternMeasuredStyle
        property alias pointerMode: preferences.patternPointerMode
    }

    property Settings scanViewSettings: Settings {
        location: EaGlobals.Vars.settingsFile
        category: "ScanViews"
        property alias mapColours: preferences.scanMapColours
        property alias mapSmooth: preferences.scanMapSmooth
        property alias stackedReversed: preferences.scanStackedReversed
        property alias stackedLegend: preferences.scanStackedLegendShown
        property alias renderer: preferences.scanRenderer
    }

    property Binding toolTipLevelShared: Binding {
        target: EaGlobals.Vars
        property: "toolTipLevel"
        value: preferences.toolTipLevel
    }
    // Until every tooltip asks the level, the older on/off switch follows it.
    property Binding toolTipSwitchShared: Binding {
        target: EaGlobals.Vars
        property: "showToolTips"
        value: preferences.toolTipLevel !== "Off"
    }
    property Binding toolTipDelayShared: Binding {
        target: EaGlobals.Vars
        property: "toolTipDelay"
        value: preferences.toolTipDelay
    }
    property Binding fitPatternUpdates: Binding {
        target: Session.project ? Session.project.fit : null
        property: "patternUpdates"
        value: preferences.scanPatternUpdates
        when: Session.project !== null
    }
    // A project opens with its blocks' positions in the selected palette; the open project's blocks keep theirs when
    // the palette changes, and the report's charts take its colours, bound here with the open project, not on the
    // Report page, which loads only once reached.
    property Binding sessionColours: Binding {
        target: Session
        property: "colourScheme"
        value: preferences.colourScheme
    }
    property Binding projectColours: Binding {
        target: Session.project
        property: "colourScheme"
        value: preferences.colourScheme
        when: Session.project !== null
    }
    property Binding reportColours: Binding {
        target: Session.project ? Session.project.report : null
        property: "colourScheme"
        value: preferences.colourScheme
        when: Session.project !== null
    }

    // A stored palette no longer offered becomes the one it reads as, so the chosen palette and the one drawn agree
    // and the settings file keeps the one shown.
    onColourSchemeChanged: ApplicationInfo.preferencesColourChanged()
    onPatternColourSchemeChanged: ApplicationInfo.preferencesLegacyPaletteChanged()
    // The app folds its sidebar groups itself, leaving pinned ones open (SideBarGroup), so the base's folding stays off.
    onAutoCollapseChanged: EaGlobals.Vars.autoCollapseSideBarGroups = false
    onEngineThreadsChanged: ApplicationInfo.persistPreference(0)
    // Saved at once too: a restart or a new window soon after the toggle must find it, and no write is left pending
    // for the settings' own schedule when the window closes.
    onScanWorkersChanged: ApplicationInfo.persistPreference(4)
    // Opens the dialog on its Performance tab: what the pages' read-only Performance lines do.
    function openPerformance() {
        preferences.dialogTab = "performance";
        preferences.dialogShown = true;
    }
    onChartIncludedOnlyChanged: ApplicationInfo.persistPreference(1)

    // Saved at once too: the renderer choice is read by the next start, which may follow at once.
    onScanRendererChanged: ApplicationInfo.persistPreference(2)

    // Saved at once too: no write of an earlier choice is left pending to land over what is read next.
    onScanPatternUpdatesChanged: ApplicationInfo.persistPreference(3)

    function apply() {
        ApplicationInfo.applyPreferences();
    }
}
