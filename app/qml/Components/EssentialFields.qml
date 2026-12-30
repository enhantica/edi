// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// The values an experiment's type needs that a data file may not state (edi ADR-0126: the wavelength, the d-to-TOF
// conversion), as fields with the title above and the unit inside. Load measured data and Create experiment show them.
// Each text is checked as it is typed, and all together, as the X-ray pair is valid or not only so.
Grid {
    id: fields

    property ProjectViewModel project: null
    property list<dataLoadEssential> essentials
    property string prefix: ""
    // The wavelength is "Wavelength 1" where a second one is asked beside it.
    property bool numbered: false
    // The refusals of a list of answers, by the project.
    property var check: answers => []
    property real fieldWidth: 0
    // The first field takes the keyboard when it appears.
    property bool takesFocus: false

    property var texts: ({})
    property var refusals: ({})
    // The items whose text the user typed: no file replaces them.
    property var typed: ({})
    signal focused(Item field)

    // An optional value (an X-ray tube's second line) may stay empty.
    readonly property bool acceptable: essentials.every(e => (refusals[e.item] ?? "") === "" && (e.optional === true || String(texts[e.item] ?? "").trim() !== ""))
    // Each named by its field's title when there are several fields.
    readonly property string refusal: essentials.filter(e => (refusals[e.item] ?? "") !== "").map(e => essentials.length > 1 ? `${title(e)}: ${refusals[e.item]}` : refusals[e.item]).join("\n")

    function title(value: dataLoadEssential): string {
        const detector = value.bank !== "" && value.file !== "" ? qsTr("%1 of %2").arg(value.bank).arg(value.file) : value.bank + value.file;
        const first = numbered && value.name === "instrument.setup_wavelength" && essentials.some(e => e.name === "instrument.setup_wavelength_2");
        const label = Session.label(value.name, first ? "doublet" : "");
        return detector === "" ? label : `${label}, ${detector}`;
    }
    // Prefilled with the values as the experiment has them. `keepTyped`: except where the user typed.
    function fill(values: list<dataLoadEssential>, keepTyped: bool): void {
        const kept = {};
        const next = {};
        for (const value of values) {
            const own = keepTyped && typed[value.item] === true;
            if (own)
                kept[value.item] = true;
            // The plain number, so the text the check reads is the number shown (not 7.00×10³).
            next[value.item] = own ? texts[value.item] : value.present === true ? String(Number(value.value)) : "";
        }
        typed = kept;
        essentials = values;
        checkAll(next);
    }
    // A file states these items: the next fill replaces their texts too.
    function forgetTyped(items: list<string>): void {
        const kept = {};
        for (const item in typed)
            if (!items.includes(item))
                kept[item] = true;
        typed = kept;
    }
    function type(item: string, text: string): void {
        typed = Object.assign({}, typed, {
            [item]: true
        });
        checkAll(Object.assign({}, texts, {
            [item]: text
        }));
    }
    function checkAll(next: var): void {
        texts = next;
        const answers = [];
        const refused = {};
        for (const e of essentials) {
            const text = NumberText.typed(String(next[e.item] ?? "").trim());
            refused[e.item] = "";
            if (text === "")
                continue;
            if (!isFinite(Number(text)))
                refused[e.item] = qsTr("Enter a number");
            else if (project !== null)
                answers.push(project.dataLoadAnswer(e.item, Number(text)));
        }
        for (const refusal of check(answers))
            if (refused[refusal.item] === "")
                refused[refusal.item] = refusal.message;
        refusals = refused;
    }
    // The values as they stand, an empty one left out; only those the user typed with `typedOnly`.
    function answers(typedOnly = false): var {
        return essentials.filter(e => String(texts[e.item] ?? "").trim() !== "" && (!typedOnly || typed[e.item] === true)).map(e => project.dataLoadAnswer(e.item, Number(NumberText.typed(texts[e.item]))));
    }

    spacing: AppSizes.inputSpacing

    Repeater {
        model: fields.essentials
        delegate: EaElements.ParamTextField {
            id: field
            required property dataLoadEssential modelData
            required property int index
            readonly property string item: modelData.item

            objectName: `${fields.prefix}.${item}`
            width: fields.fieldWidth
            parameter: ({
                    "value": fields.texts[field.item] ?? "",
                    "error": 0,
                    "enabled": true,
                    "fittable": false,
                    "shortPrettyName": fields.title(field.modelData),
                    "units": Session.units(field.modelData.name)
                })
            placeholderText: field.modelData.optional === true ? qsTr("optional") : ""
            ToolTip.text: field.modelData.file !== "" ? fields.title(field.modelData) : ""
            warned: (fields.refusals[item] ?? "") !== ""
            onTextChanged: if (text !== (fields.texts[item] ?? ""))
                fields.type(item, text)
            onActiveFocusChanged: if (activeFocus) {
                selectAll();
                fields.focused(field);
            }
            Component.onCompleted: {
                FieldTitles.align(field);
                if (index === 0 && fields.takesFocus)
                    forceActiveFocus();
            }
        }
    }
}
