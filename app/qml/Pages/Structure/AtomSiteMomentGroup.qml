// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `atom_site_moment` (edi ADR-0078; the owner, 2026-11-03): one row per atom site, as Atomic displacement — its id,
// read only; the magnetic ion its moment takes, "none" for a site without a moment, so choosing an ion marks the site
// magnetic; the three components along the cell axes, those the site symmetry leaves free editable; and the symmetry
// form crysta derives, read only. The ion belongs to the atom type, so sites of one type share it.
//
// A selector above the table shows and edits the moments in crystal axes, Cartesian (x along a, z along c*) or
// spherical form (modulus, polar and azimuthal angles in degrees), each with a read-only |M| (the owner, 2026-11-03).
// The display form is saved with the view. Edits use the moment's fitted form.
Column {
    id: group

    property StructureViewModel structure: null
    property StructureViewOptions options: null
    readonly property AtomSiteMomentListModel moments: structure ? structure.atomSiteMoments : null
    readonly property string form: options ? options.momentForm : "crystal_axes"
    readonly property bool crystalAxes: form === "crystal_axes"
    // With symmetry modes, the amplitudes are edited and the moments follow through the basis (the owner,
    // 2026-11-30): the table shows them derived, read-only.
    readonly property bool derivedFromModes: structure !== null && structure.modeFamilies.indexOf("mag") >= 0
    // A value derived from the moment (|M|, a Cartesian or spherical component): rounded by its s.u. under the
    // project's rule, or without one to the digits the crystal-axis components show.
    readonly property int significantDigits: 5
    function derivedText(value, su) {
        if (typeof value !== "number" || !isFinite(value))
            return "";
        // The value alone, rounded by its s.u.; the s.u. shows in its popup (DerivedCell; the owner, 2026-11-23).
        // The rule for numbers writes the rest, with a power of ten where that is shorter.
        const text = value === 0 || Math.abs(value) >= 0.001 && Math.abs(value) < 1000 ? NumberText.ruled(value, su) : null;
        return text ? text.value : NumberText.parameter(value, su, significantDigits);
    }
    // An angle with its unit, a dash as it is.
    function degrees(text) {
        return text === "" || text === "\u2014" ? text : `${text}\u00b0`;
    }
    // The |M| column's text, from the row's components in any form (index 6, its s.u. 7).
    function modulusText(parts) {
        if (!parts || parts.length < 8)
            return "";
        return group.derivedText(parts[6], parts[7]);
    }
    // Value k of a form (0-2): a dash where the moment does not fix it (index 9 marks them, bit k), else the value
    // with its s.u.
    function formText(parts, k) {
        if (!parts || parts.length < 6)
            return "";
        if (group.undetermined(parts, k))
            return "\u2014";
        return group.derivedText(parts[k], parts[k + 3]);
    }
    function undetermined(parts, k) {
        return parts.length > 9 && (parts[9] & (1 << k)) !== 0;
    }
    // Why an undetermined angle has no value: a zero moment fixes neither angle, one along z no azimuth.
    function undeterminedTip(parts) {
        return group.undetermined(parts, 1) ? qsTr("Undetermined: the moment is zero") : qsTr("Undetermined: the moment is along z");
    }
    // The value an edit starts from, as it shows but always plain digits.
    function editText(parts, k) {
        if (!parts || parts.length < 6 || group.undetermined(parts, k) || !isFinite(parts[k]))
            return "";
        const text = NumberText.ruled(parts[k], parts[k + 3]);
        return text ? text.value : NumberText.plain(parts[k], 10);
    }
    function suText(parts, value, su) {
        if (typeof su !== "number" || !isFinite(su))
            return "";
        return su > 0 ? NumberText.error(su, 0, value) : "";
    }
    // Why a value has no s.u. although the values it follows from were fitted (index 10); empty otherwise.
    function suReason(parts, su) {
        return typeof su === "number" && !isFinite(su) && parts[10] ? NumberText.noDerivedUncertainty : "";
    }
    readonly property string momentUnit: qsTr("Bohr magnetons")
    readonly property string angleUnit: qsTr("degrees")
    // The spherical form's items; the Cartesian one has none. An item's full name, as its crystal-axis component's.
    readonly property var sphericalItems: ["spherical_modulus", "spherical_polar", "spherical_azimuthal"]
    function itemName(component, item) {
        return component ? component.fullName.slice(0, component.fullName.lastIndexOf(".") + 1) + item : "";
    }
    // A derived value's tooltip: its s.u. and how it was found, from the fit's covariance (index 8) or propagated
    // from the components' own s.u. as if they were uncorrelated (edi ADR-0078).
    function suTip(parts, su) {
        if (typeof su !== "number")
            return "";
        if (!isFinite(su))
            return group.suReason(parts, su);
        const how = parts.length > 8 && parts[8] ? qsTr("from the fit's covariance") : qsTr("propagated as uncorrelated");
        return qsTr("s.u. %1, %2").arg(Session.display("atom_site_moment.crystalaxis_x", su)).arg(how);
    }
    function componentTip(parts, k) {
        return group.undetermined(parts, k) ? group.undeterminedTip(parts) : group.suTip(parts, parts[k + 3]);
    }
    // A spherical value's tooltip: its full name (app/data/parameter_names.tsv), then its s.u. or why it has none.
    function namedTip(uid, tip) {
        if (uid === "")
            return tip;
        const name = Session.tooltip(uid);
        return tip !== "" ? `${name}\n${tip}` : name;
    }

    spacing: AppSizes.groupContentSpacing

    component AxisCell: Loader {
        id: axisCell

        required property int axis
        required property int siteRow
        required property string axisName
        required property var momentParameter
        required property bool magnetic
        required property bool spherical
        readonly property string cellName: "atomSiteMoment." + axisName + "." + siteRow
        property int columnAlignment: Text.AlignHCenter
        // The loaded parameter cell takes its parent's height.
        height: parent ? parent.height : 0
        sourceComponent: spherical ? sphericalEditor : componentEditor

        Component {
            id: componentEditor

            ParameterCell {
                columnAlignment: axisCell.columnAlignment
                significantDigits: group.significantDigits
                objectName: axisCell.cellName
                active: axisCell.magnetic && !!item && !group.derivedFromModes
                muteDisabledValue: group.derivedFromModes
                item: axisCell.momentParameter ?? null
                ToolTip.text: item !== null ? qsTr("%1, %2").arg(item.toolTip).arg(item.displayUnits) : ""
                helpToolTip: true
            }
        }

        Component {
            id: sphericalEditor

            DerivedCell {
                readonly property var componentItem: axisCell.momentParameter
                columnAlignment: axisCell.columnAlignment
                objectName: axisCell.cellName
                shownValue: componentItem ? componentItem.fileValue : ""
                fullValue: componentItem ? NumberText.plainFull(componentItem.value) : ""
                uid: componentItem ? componentItem.uid : ""
                derivedName: componentItem ? componentItem.fullName : ""
                shortName: componentItem ? componentItem.tableName : ""
                sourceItem: componentItem ?? null
                derivedUnits: componentItem ? componentItem.displayUnits : ""
                editText: fullValue
                editable: axisCell.magnetic && !group.derivedFromModes
                active: !group.derivedFromModes
                onCommitted: number => group.moments.setComponent(axisCell.siteRow, "crystal_axes", axisCell.axis, number)
            }
        }
    }

    SelectorField {
        objectName: "atomSiteMoments.form"
        width: EaStyle.Sizes.sideBarContentWidth
        uid: "structure_view.moment_form"
        options: group.options ? group.options.momentFormOptions : null
        token: group.form
        // Greyed until a site has a moment: every site starts with none (the owner, 2026-11-14).
        writable: group.structure !== null && group.structure.magnetic
        disabledReason: qsTr("Choose a magnetic ion for a site to give it a moment")
        onSelected: token => group.options.momentForm = token
    }

    DataTable {
        id: table
        objectName: "atomSiteMoments.list"
        visible: group.crystalAxes
        defaultInfoText: qsTr("No atom sites yet")
        sourceModel: group.moments
        // Narrowed to its numbers' shortest whole forms, it scrolls sideways, the row number and the label kept in view
        // (ADR-0103, as Atom sites).
        scrollsInSidebar: true
        narrowsFirst: true
        pinnedColumns: 2
        // As the cells below show them.
        columnNumbers: {
            const component = role => row => group.moments.text(row, "ion") === "none" ? "" : NumberText.shown(group.moments.item(row, role), group.significantDigits);
            const angle = k => row => group.degrees(group.formText(group.moments.components(row, "spherical"), k));
            return {
                3: component("mx"),
                4: component("my"),
                5: component("mz"),
                6: row => group.modulusText(group.moments.components(row, "crystal_axes")),
                7: angle(1),
                8: angle(2)
            };
        }

        // The symmetry form takes what the equal component columns leave, right-aligned like the components, so it
        // stands clear of |M| (the owner, 2026-11-03).
        // |M| and its two angles beside the components, read only (edi ADR-0089 point 6).
        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "name", "short", "value", "value", "value", "value", "value", "value", "text"]
        // The ion with its list's arrow, whose room starts at the text: less the space IconLine leaves between pieces.
        columnTexts: ["", "label", group.derivedFromModes ? "ion" : row => [
                    {
                        text: group.moments.text(row, "ion")
                    },
                    {
                        fixed: AppSizes.listArrowRoom - EaStyle.Sizes.fontPixelSize * 0.5
                    }
                ], "", "", "", "", "", "", "symmform"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "atom_site.id"
            }
            // The magnetic form factor, by its ion (the owner, 2026-11-03).
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "magnetic_form_factor.ion"
                // "Ion": the group's title already says magnetic (no title repeats its group's, N10).
                longText: qsTr("Ion")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                objectName: "atomSiteMoments.header.crystalaxis_x"
                uid: "atom_site_moment.crystalaxis_x"
                unitName: group.momentUnit
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "atom_site_moment.crystalaxis_y"
                unitName: group.momentUnit
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "atom_site_moment.crystalaxis_z"
                unitName: group.momentUnit
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "atom_site_moment.spherical_modulus"
                unitName: group.momentUnit
            }
            // The angles without units, which the cells show, so the title is never cut (the owner, 2026-11-23).
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                objectName: "atomSiteMoments.header.spherical_polar"
                uid: "atom_site_moment.spherical_polar"
                unitName: group.angleUnit
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "atom_site_moment.spherical_azimuthal"
                unitName: group.angleUnit
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "atom_site_moment.symmform"
                longText: qsTr("Symmetry")
            }
        }

        delegate: TableRow {
            id: row

            // The moment in spherical form, for the read-only angles; read again whenever a component changes.
            readonly property var sphericalParts: {
                const changes = [row.mx, row.my, row.mz].map(item => item ? [item.value, item.uncertainty] : null);
                if (!row.magnetic || !group.moments || !changes || group.moments.revision < 0)
                    return [];
                return group.moments.components(row.index, "spherical");
            }

            required property string label
            required property string ion
            required property var mx
            required property var my
            required property var mz
            required property string symmform
            required property bool sphericalForm
            // The site's element: the ion choices follow it.
            required property string type
            readonly property bool magnetic: ion !== "none"

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            // An atom's id is edited in the Atom sites table only.
            TextCell {
                objectName: `atomSiteMoment.label.${row.index}`
                horizontalAlignment: Text.AlignLeft
                readOnly: true
                value: row.label
            }
            ComboCell {
                SearchableComboBox {
                    horizontalAlignment: Text.AlignLeft
                    objectName: `atomSiteMoment.ion.${row.index}`
                    // Set by the magnetic modes: shown, not chosen here.
                    readOnly: group.derivedFromModes
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.moments ? group.moments.ions(row.index, row.type) : []
                    currentIndex: group.moments ? group.moments.ions(row.index, row.type).indexOf(row.ion) : -1
                    // A moment row comes or goes, which rebuilds this table: it runs after the popup has closed.
                    onActivated: index => {
                        const site = row.index;
                        const ion = textAt(index);
                        const moments = group.moments;
                        currentIndex = Qt.binding(() => group.moments ? group.moments.ions(row.index, row.type).indexOf(row.ion) : -1);
                        Qt.callLater(() => moments.setIon(site, ion));
                    }
                    ToolTip.text: qsTr("The magnetic ion whose form factor the moment takes, shared by every site of the atom type; none: the site has no moment")
                }
            }
            AxisCell {
                axis: 0
                siteRow: row.index
                axisName: "mx"
                momentParameter: row.mx
                magnetic: row.magnetic
                spherical: row.sphericalForm
            }
            AxisCell {
                axis: 1
                siteRow: row.index
                axisName: "my"
                momentParameter: row.my
                magnetic: row.magnetic
                spherical: row.sphericalForm
            }
            AxisCell {
                axis: 2
                siteRow: row.index
                axisName: "mz"
                momentParameter: row.mz
                magnetic: row.magnetic
                spherical: row.sphericalForm
            }
            // The moment's modulus, read only.
            DerivedCell {
                objectName: `atomSiteMoment.modulus.${row.index}`
                // Read again whenever a component's value or s.u. changes.
                readonly property var parts: {
                    const changes = [row.mx, row.my, row.mz].map(item => item ? [item.value, item.uncertainty] : null);
                    if (!row.magnetic || !group.moments || !changes || group.moments.revision < 0)
                        return [];
                    return group.moments.components(row.index, "crystal_axes");
                }
                shownValue: group.modulusText(parts)
                fullValue: parts.length > 7 ? NumberText.plainFull(parts[6]) : ""
                uncertainty: parts.length > 7 ? group.suText(parts, parts[6], parts[7]) : ""
                uncertaintyReason: group.suReason(parts, parts[7])
                ToolTip.text: group.namedTip(uid, group.suTip(parts, parts[7]))
                uid: "atom_site_moment.spherical_modulus"
                derivedName: group.itemName(row.mx, "spherical_modulus")
                shortName: Session.parameterTitle(uid)
                sourceItem: row.mx ?? null
                derivedUnits: row.mx ? row.mx.displayUnits : ""
            }
            // The polar and azimuthal angles, read only: the spherical form's own, a dash where the moment fixes none.
            DerivedCell {
                objectName: `atomSiteMoment.angle1.${row.index}`
                readonly property var parts: row.sphericalParts
                shownValue: parts.length > 5 ? group.degrees(group.formText(parts, 1)) : ""
                fullValue: parts.length > 5 && !group.undetermined(parts, 1) ? NumberText.plainFull(parts[1]) : ""
                uncertainty: parts.length > 5 && !group.undetermined(parts, 1) ? group.suText(parts, parts[1], parts[4]) : ""
                uncertaintyReason: group.undetermined(parts, 1) ? "" : group.suReason(parts, parts[4])
                ToolTip.text: group.namedTip(uid, group.componentTip(parts, 1))
                uid: "atom_site_moment.spherical_polar"
                derivedName: group.itemName(row.mx, "spherical_polar")
                shortName: Session.parameterTitle(uid)
                sourceItem: row.mx ?? null
                derivedUnits: "\u00b0"
            }
            DerivedCell {
                objectName: `atomSiteMoment.angle2.${row.index}`
                readonly property var parts: row.sphericalParts
                shownValue: parts.length > 5 ? group.degrees(group.formText(parts, 2)) : ""
                fullValue: parts.length > 5 && !group.undetermined(parts, 2) ? NumberText.plainFull(parts[2]) : ""
                uncertainty: parts.length > 5 && !group.undetermined(parts, 2) ? group.suText(parts, parts[2], parts[5]) : ""
                uncertaintyReason: group.undetermined(parts, 2) ? "" : group.suReason(parts, parts[5])
                ToolTip.text: group.namedTip(uid, group.componentTip(parts, 2))
                uid: "atom_site_moment.spherical_azimuthal"
                derivedName: group.itemName(row.mx, "spherical_azimuthal")
                shortName: Session.parameterTitle(uid)
                sourceItem: row.mx ?? null
                derivedUnits: "\u00b0"
            }
            // Derived from the site and the magnetic group: read only. Aligned as the components are, so the table
            // treats it as a number column (DataTable.kindOf).
            TextCell {
                property int columnAlignment: Text.AlignRight

                objectName: `atomSiteMoment.symmform.${row.index}`
                horizontalAlignment: columnAlignment
                readOnly: true
                value: row.symmform
            }
        }
    }

    // The moments in Cartesian or spherical form: each component converted from the crystal axes, its s.u. in its
    // tooltip, and an edit converted back (AtomSiteMomentListModel.setComponent).
    DataTable {
        id: converted
        objectName: "atomSiteMoments.converted"
        visible: !group.crystalAxes
        defaultInfoText: qsTr("No atom sites yet")
        sourceModel: group.moments
        // Narrowed to its numbers' shortest whole forms, it scrolls sideways, the row number and the label kept in view
        // (ADR-0103, as Atom sites).
        scrollsInSidebar: true
        narrowsFirst: true
        pinnedColumns: 2
        // As the cells below show them.
        columnNumbers: {
            const shown = k => row => group.formText(group.moments.components(row, group.form), k);
            const numbers = {
                3: shown(0),
                4: shown(1),
                5: shown(2)
            };
            if (!converted.spherical)
                numbers[6] = row => group.modulusText(group.moments.components(row, group.form));
            return numbers;
        }

        readonly property bool spherical: group.form === "spherical"
        // The Cartesian titles; the spherical ones are the parameters' own (app/data/parameter_names.tsv).
        readonly property var titles: [qsTr("Mx (x ‖ a)"), qsTr("My"), qsTr("Mz (z ‖ c*)")]

        // In spherical form the modulus is the first component, so the |M| column takes no width and is hidden.
        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "name", "short", "value", "value", "value", spherical ? 0.001 : "value", "text"]
        columnTexts: ["", "label", "ion", "", "", "", "", "symmform"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "atom_site.id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "magnetic_form_factor.ion"
                // "Ion": the group's title already says magnetic (no title repeats its group's, N10).
                longText: qsTr("Ion")
            }
            HeaderLabel {
                id: formTitle0
                horizontalAlignment: Text.AlignHCenter
                uid: converted.spherical ? "atom_site_moment." + group.sphericalItems[0] : ""
                unitName: group.momentUnit
                withUnits: false
                longText: formTitle0.uid !== "" ? (formTitle0.parameterTitle || formTitle0.registryLong) + formTitle0.unitsText : converted.titles[0]
                shortText: formTitle0.uid !== "" && formTitle0.registryShort !== "" ? formTitle0.registryShort + formTitle0.unitsText : ""
            }
            HeaderLabel {
                id: formTitle1
                horizontalAlignment: Text.AlignHCenter
                uid: converted.spherical ? "atom_site_moment." + group.sphericalItems[1] : ""
                unitName: group.angleUnit
                withUnits: true
                longText: formTitle1.uid !== "" ? (formTitle1.parameterTitle || formTitle1.registryLong) + formTitle1.unitsText : converted.titles[1]
                shortText: formTitle1.uid !== "" && formTitle1.registryShort !== "" ? formTitle1.registryShort + formTitle1.unitsText : ""
            }
            HeaderLabel {
                id: formTitle2
                horizontalAlignment: Text.AlignHCenter
                uid: converted.spherical ? "atom_site_moment." + group.sphericalItems[2] : ""
                unitName: group.angleUnit
                withUnits: true
                longText: formTitle2.uid !== "" ? (formTitle2.parameterTitle || formTitle2.registryLong) + formTitle2.unitsText : converted.titles[2]
                shortText: formTitle2.uid !== "" && formTitle2.registryShort !== "" ? formTitle2.registryShort + formTitle2.unitsText : ""
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                visible: !converted.spherical
                text: Session.label("atom_site_moment.spherical_modulus")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "atom_site_moment.symmform"
                longText: qsTr("Symmetry")
            }
        }

        delegate: TableRow {
            id: formRow

            required property string label
            required property string ion
            required property var mx
            required property var my
            required property var mz
            required property string symmform
            // The site's element: the ion choices follow it.
            required property string type
            readonly property bool magnetic: ion !== "none"
            // The moment in the chosen form, read again whenever a crystal-axis value or s.u. changes.
            readonly property var parts: {
                const changes = [mx, my, mz].map(item => item ? [item.value, item.uncertainty] : null);
                return magnetic && group.moments && changes && group.moments.revision >= 0 ? group.moments.components(index, group.form) : [];
            }
            // Component k's popup: its value in full, its s.u., its item, its name, its unit and its cell's tooltip.
            function determined(k): bool {
                return parts.length > 5 && !group.undetermined(parts, k);
            }
            function full(k): string {
                return determined(k) ? NumberText.plainFull(parts[k]) : "";
            }
            function su(k): string {
                return determined(k) ? group.suText(parts, parts[k], parts[k + 3]) : "";
            }
            function suReason(k): string {
                return determined(k) ? group.suReason(parts, parts[k + 3]) : "";
            }
            function uid(k): string {
                return converted.spherical ? "atom_site_moment." + group.sphericalItems[k] : "";
            }
            function name(k): string {
                return converted.spherical ? group.itemName(mx, group.sphericalItems[k]) : qsTr("%1 of %2").arg(["Mx", "My", "Mz"][k]).arg(label);
            }
            function short(k): string {
                return converted.spherical ? Session.parameterTitle(uid(k)) : ["Mx", "My", "Mz"][k];
            }
            function unit(k): string {
                return converted.spherical && k > 0 ? "\u00b0" : mx ? mx.displayUnits : "";
            }

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: formRow.index + 1
            }
            TextCell {
                horizontalAlignment: Text.AlignLeft
                readOnly: true
                value: formRow.label
            }
            TextCell {
                horizontalAlignment: Text.AlignLeft
                readOnly: true
                value: formRow.ion
            }
            // Each component opens its popup, as every value's cell does: typed there, converted back to the crystal axes.
            DerivedCell {
                objectName: `atomSiteMoment.form.0.${formRow.index}`
                shownValue: group.formText(formRow.parts, 0)
                fullValue: formRow.full(0)
                uncertainty: formRow.su(0)
                uncertaintyReason: formRow.suReason(0)
                uid: formRow.uid(0)
                derivedName: formRow.name(0)
                shortName: formRow.short(0)
                sourceItem: formRow.mx ?? null
                derivedUnits: formRow.unit(0)
                editable: formRow.magnetic && !group.derivedFromModes
                active: !group.derivedFromModes
                editText: group.editText(formRow.parts, 0)
                ToolTip.text: group.namedTip(formRow.uid(0), group.componentTip(formRow.parts, 0))
                onCommitted: number => group.moments.setComponent(formRow.index, group.form, 0, number)
            }
            DerivedCell {
                objectName: `atomSiteMoment.form.1.${formRow.index}`
                shownValue: group.formText(formRow.parts, 1)
                fullValue: formRow.full(1)
                uncertainty: formRow.su(1)
                uncertaintyReason: formRow.suReason(1)
                uid: formRow.uid(1)
                derivedName: formRow.name(1)
                shortName: formRow.short(1)
                sourceItem: formRow.mx ?? null
                derivedUnits: formRow.unit(1)
                editable: formRow.magnetic && !group.derivedFromModes
                active: !group.derivedFromModes
                editText: group.editText(formRow.parts, 1)
                ToolTip.text: group.namedTip(formRow.uid(1), group.componentTip(formRow.parts, 1))
                onCommitted: number => group.moments.setComponent(formRow.index, group.form, 1, number)
            }
            DerivedCell {
                objectName: `atomSiteMoment.form.2.${formRow.index}`
                shownValue: group.formText(formRow.parts, 2)
                fullValue: formRow.full(2)
                uncertainty: formRow.su(2)
                uncertaintyReason: formRow.suReason(2)
                uid: formRow.uid(2)
                derivedName: formRow.name(2)
                shortName: formRow.short(2)
                sourceItem: formRow.mx ?? null
                derivedUnits: formRow.unit(2)
                editable: formRow.magnetic && !group.derivedFromModes
                active: !group.derivedFromModes
                editText: group.editText(formRow.parts, 2)
                ToolTip.text: group.namedTip(formRow.uid(2), group.componentTip(formRow.parts, 2))
                onCommitted: number => group.moments.setComponent(formRow.index, group.form, 2, number)
            }
            // Derived, as |M| in the crystal-axes table: its value alone, its s.u. in the popup a click opens (F3a).
            DerivedCell {
                objectName: `atomSiteMoment.formModulus.${formRow.index}`
                visible: !converted.spherical
                shownValue: group.modulusText(formRow.parts)
                fullValue: formRow.parts.length > 7 ? NumberText.plainFull(formRow.parts[6]) : ""
                uncertainty: formRow.parts.length > 7 ? group.suText(formRow.parts, formRow.parts[6], formRow.parts[7]) : ""
                uncertaintyReason: group.suReason(formRow.parts, formRow.parts[7])
                ToolTip.text: group.suTip(formRow.parts, formRow.parts[7])
                uid: "atom_site_moment.spherical_modulus"
                derivedName: group.itemName(formRow.mx, "spherical_modulus")
                shortName: Session.label(uid)
                sourceItem: formRow.mx ?? null
                derivedUnits: formRow.mx ? formRow.mx.displayUnits : ""
            }
            TextCell {
                property int columnAlignment: Text.AlignRight

                horizontalAlignment: columnAlignment
                readOnly: true
                value: formRow.symmform
            }
        }
    }

    // An edit the site symmetry does not allow is not made: the reason shows in the app's error popup and the Messages
    // center (the owner, 2026-11-19).
    Connections {
        target: group.moments
        function onRefusalChanged() {
            if (group.moments && group.moments.refusal !== "") {
                Session.reportRefusal(group.moments.refusal);
                group.moments.clearRefusal();
            }
        }
    }
}
