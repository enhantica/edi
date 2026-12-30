// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A table cell choosing one value of a tag family (the owner, 2026-12-08): the value's chip and the caret, as a Type
// cell draws them, opening a menu of the family's options, each its chip and its name. `chosen` reports the pick; the
// owner applies it (and may ask first).
// With `checkedTokens` (the tokens that are on), several at once: each row has a check box before its chip, a click turns it
// on or off (`tokenToggled`) and the menu stays open until a click outside or Esc. `entries` gives the options as a list,
// [{token, label, enabled}], where no option model exists.
TypeTagsCell {
    id: cell

    // A menu row that keeps its index, so it can be put in its place.
    component MenuOption: EaElements.MenuItem {
        required property int index
    }

    property OptionListModel options: null
    property var entries: null
    property var checkedTokens: null
    readonly property bool multiple: checkedTokens !== null
    property string family: ""
    property string token: ""
    signal chosen(string token)
    signal tokenToggled(string token, bool on)

    tags: family !== "" && token !== "" ? [Session.tag(family, token)] : []
    onClicked: {
        if (menu.visible && !menu.closing) {
            menu.close();
            return;
        }
        // Qt ignores a menu asked to open while it still fades out, so that closing is ended first.
        if (menu.closing)
            AppState.retirePopup(menu);
        menu.popup(cell, 0, cell.height);
    }

    EaElements.Menu {
        id: menu
        objectName: cell.objectName !== "" ? `${cell.objectName}.menu` : ""
        // A press on the cell leaves the menu to the cell's click.
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
        property bool closing: false
        onAboutToHide: closing = true
        onClosed: closing = false
        Instantiator {
            model: cell.entries ? cell.entries.length : cell.options && cell.options.revision >= 0 ? cell.options.count : 0
            delegate: MenuOption {
                id: item
                readonly property string value: cell.entries ? cell.entries[index].token : cell.options ? cell.options.tokenAt(index) : ""
                readonly property bool on: cell.multiple && cell.checkedTokens.indexOf(value) >= 0
                // Checkable for the check box's look; the box is drawn before the chip, not as the item's own indicator.
                checkable: cell.multiple
                checked: on
                indicator: null
                readonly property tagChipData tag: Session.tag(cell.family, value)
                objectName: cell.objectName !== "" ? `${cell.objectName}.option.${value}` : ""
                enabled: cell.entries ? cell.entries[index].enabled !== false : cell.options !== null && cell.options.isEnabled(value)
                // A combo box list's row, evenly spaced (the owner, 2026-12-08).
                height: EaStyle.Sizes.comboBoxHeight
                topPadding: 0
                bottomPadding: 0
                leftPadding: chip.x + chip.width + EaStyle.Sizes.fontPixelSize * 0.5
                text: cell.entries ? cell.entries[index].label : cell.options ? cell.options.labelOf(value) : ""
                EaElements.CheckIndicator {
                    id: check
                    visible: cell.multiple
                    control: item
                    x: EaStyle.Sizes.fontPixelSize
                    anchors.verticalCenter: parent.verticalCenter
                    checkState: item.on ? Qt.Checked : Qt.Unchecked
                }
                TagChip {
                    id: chip
                    x: cell.multiple ? check.x + check.width + EaStyle.Sizes.fontPixelSize * 0.5 : EaStyle.Sizes.fontPixelSize
                    anchors.verticalCenter: parent.verticalCenter
                    ink: !item.enabled ? EaStyle.Colors.themeForegroundDisabled : (EaStyle.Colors.isDarkPalette ? item.tag.dark : item.tag.light) || EaStyle.Colors.themeForeground
                    outlined: item.tag.outlined
                    icon: item.tag.glyph
                    label: item.tag.label
                }
                // One toggle for a row of a multi-select menu, by pointer, keyboard or the item's action.
                function toggle() {
                    cell.tokenToggled(value, !on);
                }
                onTriggered: {
                    if (cell.multiple)
                        toggle();
                    else if (value !== cell.token)
                        cell.chosen(value);
                }
                // A click, Return or Space toggles the row without triggering it, so the menu stays open.
                Keys.onPressed: event => {
                    if (cell.multiple && item.enabled && [Qt.Key_Return, Qt.Key_Enter, Qt.Key_Space].includes(event.key)) {
                        item.toggle();
                        event.accepted = true;
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    enabled: cell.multiple && item.enabled
                    onClicked: item.toggle()
                }
            }
            // In the options' order, however the rows are made.
            onObjectAdded: (index, object) => {
                let at = 0;
                while (at < menu.count && (menu.itemAt(at) as MenuOption)?.index < index)
                    ++at;
                menu.insertItem(at, object);
            }
            onObjectRemoved: (index, object) => menu.removeItem(object)
        }
    }
}
