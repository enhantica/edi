// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A category's type selector: the base's ParamComboBox over the core's supported options for the
// block's type, showing the stored token. `selected` carries the token the user chose; the owner
// writes it through the view-model's core call. A refused choice returns the selector to the
// stored token and shows the core's message, as ParameterField does. A selector of a `.edi` item names it by `uid`:
// its label comes from crysta's dictionary and its tooltip names the item and the token stored (edi ADR-0051).
EaElements.ParamComboBox {
    id: selector

    required property OptionListModel options
    property string uid: ""
    property string label: uid !== "" ? Session.label(uid) : ""
    property string token: ""
    property bool writable: true
    // Why the last choice in this option model was refused.
    property string refusal: ""
    // The ruled-out option last reached by key or wheel; its reason shows until the option can be picked.
    property string ruledOutToken: ""
    // What `auto` resolves to, shown after it in grey ("auto · arpls"); empty shows the choice alone.
    property string resolved: ""
    // A hint shown the same way after any choice ("Cylinder · platelet"); empty shows the choice alone.
    property string note: ""
    // A help text of the caller's own, shown instead of the dictionary's; set it here, not as `ToolTip.text`, which this
    // component derives so that a refusal and a disabled reason come first.
    property string helpText: ""
    // Choosing the stored token again is passed on as a choice (the peak profile: a TCH profile read without Z gains it).
    property bool reselect: false
    signal selected(string token)
    property var editorLife: ({
            alive: true
        })
    property var activation: null
    Component.onDestruction: ApplicationInfo.editorDestroyed()

    // Shares the row's width with its siblings at the input spacing, as ParamTextField does (the base's
    // ParamComboBox assumes a wider gap).
    width: (EaStyle.Sizes.sideBarContentWidth - (parent.children.length - 1) * AppSizes.inputSpacing) / parent.children.length
    parameter: ({
            "value": selector.token,
            "shortPrettyName": selector.label
        })
    model: options
    textRole: "label"
    // A short form per token, shown when the whole name does not fit the box; the list shows the whole names (the owner,
    // 2026-11-23). By default the options model's (the label registry's `uid=token`: beam mode's CWL, TOF), so the box
    // and its list name a token from one source.
    property var shortForms: ({})
    // Whether the tokens are the dictionary item's options. A selector over its own values (a count) sets it false: then
    // the dictionary is never asked for an option's short form or tooltip, which it does not have.
    property bool dictionaryOptions: true
    readonly property string registryShortForm: dictionaryOptions && options && options.revision >= 0 && token !== "" ? options.shortForm(token) : ""
    readonly property string greyText: resolved !== "" && token === "auto" ? resolved : note
    readonly property bool showsResolved: greyText !== ""
    readonly property real textRoom: width - leftPadding - rightPadding - contentItemLabel.leftPadding - contentItemLabel.rightPadding
    TextMetrics {
        id: choiceMetrics
        font: selector.font
        text: selector.currentText
    }
    // Without a short form of its own, a name with abbreviations in brackets ("... (TCH) + ... (FCJ)") shortens to them.
    readonly property string bracketForm: (currentText.match(/\(([^()]+)\)/g) ?? []).map(part => part.slice(1, -1)).join(" + ")
    readonly property string shortForm: (shortForms[token] ?? "") !== "" ? shortForms[token] : registryShortForm !== "" ? registryShortForm : bracketForm
    displayText: showsResolved ? `${currentText} <span style="color: ${EaStyle.Colors.textSecondary}; font-size: ${EaStyle.Sizes.textMinorPixelSize}px">· ${greyText}</span>` : choiceMetrics.advanceWidth > textRoom && shortForm !== "" ? shortForm : currentText
    // Plain text elides at the box's end; rich text (the resolved choice in grey) cannot, and ran into the next box.
    textFormat: showsResolved ? Text.RichText : Text.PlainText
    elide: Text.ElideRight
    valueRole: "token"
    enabled: writable && options !== null && options.count > 0
    // A selector that cannot be written (Facility, Instrument) shows its choice as a read-only value, not as disabled.
    foregroundColor: !writable && options !== null && options.count > 0 ? EaStyle.Colors.textReadOnly : _foregroundColor()
    currentIndex: options && options.revision >= 0 ? options.indexOf(token) : -1
    // Why the selector is disabled and what enables it, shown instead of its help while it is.
    property string disabledReason: ""
    // Why its ruled-out options cannot be picked, shown on hover over each of them in the list.
    property string optionDisabledReason: ""
    ToolTip.text: !enabled && disabledReason !== "" ? disabledReason : helpText !== "" ? helpText : uid === "" ? "" : dictionaryOptions ? Session.optionTooltip(uid, token) : Session.tooltip(uid)
    toolTipWarning: ruledOutToken !== "" && options && options.revision >= 0 && !options.isEnabled(ruledOutToken) ? (optionDisabledReason !== "" ? optionDisabledReason : qsTr("This option does not go with the other choices made here: change those first")) : refusal

    onTokenChanged: refusal = ruledOutToken = ""
    onOptionsChanged: refusal = ruledOutToken = ""
    // Its title as every field's: left, inset as a combo box's, ending in "…" (edi ADR-0017 §5).
    Component.onCompleted: {
        FieldTitles.align(selector);
        textInset = contentItemLabel.leftPadding;
        contentItemLabel.leftPadding = Qt.binding(() => selector.textInset + selector.tagColumn);
    }

    // The type popups' tags (the owner, 2026-12-07): with `tagFamily` set (a family of app/examples/tags.json), each
    // option, the shown one and the list's, starts with its tag's chip as the tables draw it, in a column as wide as the
    // widest chip at the field's own text inset; a disabled selector greys the chip with its text.
    property string tagFamily: ""
    property real textInset: 0
    function tagOf(token: string): var {
        return tagFamily !== "" && token !== "" ? Session.tag(tagFamily, token) : ({});
    }
    function tagInk(tag: var, allowed: bool): color {
        if (!allowed)
            return EaStyle.Colors.themeForegroundDisabled;
        const ink = EaStyle.Colors.isDarkPalette ? tag.dark : tag.light;
        return ink ? ink : EaStyle.Colors.themeForeground;
    }
    readonly property real tagColumn: {
        if (tagFamily === "" || options === null || options.revision < 0)
            return 0;
        let widest = 0;
        for (let i = 0; i < options.count; ++i) {
            const tag = tagOf(options.tokenAt(i));
            if (tag.label)
                widest = Math.max(widest, tagMetrics.advanceWidth(tag.label) + (tag.glyph ? EaStyle.Sizes.smallIconPixelSize + AppSizes.fieldSpacing / 2 : 0) + 2 * AppSizes.fieldSpacing);
        }
        return widest > 0 ? Math.ceil(widest + EaStyle.Sizes.fontPixelSize * 0.5) : 0;
    }
    // TagChip's label font.
    FontMetrics {
        id: tagMetrics
        font.family: selector.font.family
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
    }
    TagChip {
        objectName: selector.objectName !== "" ? `${selector.objectName}.tag` : ""
        readonly property var tag: selector.tagOf(selector.token)
        visible: selector.tagColumn > 0 && (tag.label ?? "") !== ""
        ink: selector.tagInk(tag, selector.enabled)
        outlined: tag.outlined === true
        icon: tag.glyph ?? ""
        label: tag.label ?? ""
        x: selector.contentItem.x + selector.textInset
        y: selector.contentItem.y + (selector.contentItem.height - height) / 2
    }

    // The base's menu item for an option the other choices rule out (OptionListModel's `enabled`): not pickable, and
    // drawn in the disabled colour, which the base's item does not do itself (the owner, 2026-11-16).
    delegate: EaElements.MenuItem {
        id: option
        required property var model
        required property int index
        readonly property bool allowed: model.enabled !== false
        objectName: selector.objectName !== "" ? `${selector.objectName}.option.${index}` : ""
        // Its tag's chip in the column on its left (tagFamily), where the closed field draws its own.
        Component.onCompleted: {
            if (selector.tagColumn > 0)
                leftPadding = Qt.binding(() => selector.textInset + selector.tagColumn);
        }
        TagChip {
            objectName: selector.objectName !== "" ? `${selector.objectName}.option.${option.index}.tag` : ""
            readonly property var tag: selector.tagOf(option.model.token ?? "")
            visible: selector.tagColumn > 0 && (tag.label ?? "") !== ""
            ink: selector.tagInk(tag, option.allowed && selector.enabled)
            outlined: tag.outlined === true
            icon: tag.glyph ?? ""
            label: tag.label ?? ""
            x: selector.textInset
            anchors.verticalCenter: parent.verticalCenter
        }
        width: parent !== null ? parent.width : 0
        height: EaStyle.Sizes.comboBoxHeight
        font.family: selector.font.family
        textFormat: Text.RichText
        elide: selector.elide
        text: allowed ? (model.label ?? "") : `<font color="${EaStyle.Colors.themeForegroundDisabled}">${model.label ?? ""}</font>`
        enabled: allowed
        highlighted: selector.highlightedIndex === index
        hoverEnabled: selector.hoverEnabled
        warned: !allowed && selector.optionDisabledReason !== ""
        ToolTip.text: allowed ? "" : selector.optionDisabledReason
    }

    onActivated: index => {
        // A ruled-out option reached by key or wheel is not taken, and the field says why.
        ruledOutToken = options && !options.isEnabled(options.tokenAt(index)) ? options.tokenAt(index) : "";
        if (ruledOutToken !== "") {
            currentIndex = Qt.binding(() => options && options.revision >= 0 ? options.indexOf(selector.token) : -1);
            return;
        }
        if (options && options.tokenAt(index) === selector.token && selector.reselect) {
            selector.selected(selector.token);
            return;
        }
        ApplicationInfo.activateSelector(index, () => {
            currentIndex = Qt.binding(() => options && options.revision >= 0 ? options.indexOf(selector.token) : -1);
        });
    }
}
