// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "NativeTurn.js" as Turn

Item {
    ApplicationWindow {
        id: host
        width: 900
        height: 600
        visible: true

        Column {
            width: parent.width
            ParentSpaceGroupGroup {
                id: parentFields
                structure: Session.project?.currentStructure ?? null
            }
            PropagationVectorsGroup {
                id: vectors
                width: parent.width
                structure: Session.project?.currentStructure ?? null
            }
        }
    }

    TestCase {
        id: test
        name: "MagneticParentOutput"
        when: windowShown
        property string selector: ""

        function init() {
            selector = Turn.begin(test, Probe, message => test.warn(message));
        }
        function cleanup() {
            Session.closeProject();
            Turn.end(selector, message => test.warn(message));
        }
        function openChild(text, native) {
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/note-unlinked"));
            const files = SettingsProof.emptyDirectory();
            const fileName = native ? "child.edi" : "child.mcif";
            text = text.replace(/^data_[^\n]+/m, "data_probe");
            verify(SettingsProof.write(files, fileName, text), "The authored magnetic file is available at the real Open entrance");
            verify(Session.openProject(root), "The focused desktop project opens");
            const refusal = Qt.createQmlObject('import QtTest; SignalSpy {}', test);
            refusal.target = Session.project;
            refusal.signalName = "refused";
            const loaded = Session.project.loadStructure(Qt.resolvedUrl(files + "/" + fileName));
            const explanation = refusal.signalArguments.map(args => args[0]).join("; ");
            refusal.destroy();
            verify(loaded, "The magnetic file is admitted by Edi. " + explanation);
            const child = Session.project.currentStructure;
            verify(child?.magnetic, "The imported magnetic child is current");
            return child;
        }
        function test_resolved_parent_data() {
            return [
                {
                    tag: "numeric-p1",
                    file: "doubled_c_numeric_parent.mcif",
                    name: "P1",
                    number: "1"
                },
                {
                    tag: "named-immm",
                    file: "immm_named_parent.mcif",
                    name: "Immm",
                    number: "71"
                }
            ];
        }
        function test_resolved_parent(data) {
            openChild(SettingsProof.repoText("tests/fixtures/magnetic_pnma/" + data.file), false);
            const name = findChild(parentFields, "parentSpaceGroup.name");
            const number = findChild(parentFields, "parentSpaceGroup.number");
            verify(name?.visible && number?.visible, "The actual parent name and IT number fields are rendered");
            compare(name.text.replace(/\s/g, ""), data.name, "The displayed symbol identifies the declared parent");
            compare(number.text.trim(), data.number, "The displayed IT number identifies the declared parent");
        }

        function test_propagation_empty_state_data() {
            return [
                {
                    tag: "bns-only"
                },
                {
                    tag: "operators-only"
                },
                {
                    tag: "identity-explicit"
                },
                {
                    tag: "identity-shorthand"
                },
                {
                    tag: "identity-arithmetic"
                },
                {
                    tag: "transformed"
                },
                {
                    tag: "reversing"
                },
                {
                    tag: "written"
                }
            ];
        }
        function test_propagation_empty_state(data) {
            const source = SettingsProof.repoText("tests/fixtures/magnetic_pnma/doubled_c_numeric_parent.mcif");
            const reversing = data.tag === "reversing" || data.tag === "written";
            const parentless = data.tag === "bns-only" || data.tag === "operators-only";
            const native = !parentless;
            const authoredMap = {
                "identity-explicit": "a,b,c;0,0,0",
                "identity-shorthand": "a,b,c",
                "identity-arithmetic": "a,b,c;1/2-1/2,0,0",
                "transformed": "a,b,2c;0,0,0",
                "reversing": "a,b,2c;0,0,0",
                "written": "a,b,2c;0,0,0"
            };
            let text;
            if (native) {
                text = SettingsProof.repoText("tests/fixtures/magnetic_type_iv/gui/note-unlinked/structures/parent.edi");
                if (!data.tag.startsWith("identity"))
                    text = text.replace("_cell.length_c 10", "_cell.length_c 20");
                text += "_parent_space_group.IT_number 1\n_parent_space_group.child_transform_Pp_abc '" + authoredMap[data.tag] + "'\n";
                text += "loop_\n_space_group_symop_magn_operation.id\n_space_group_symop_magn_operation.xyz\n1 x,y,z,+1\n";
                if (reversing)
                    text += "2 x,y,z+1/2,-1\n";
            } else {
                text = source.replace(/^_parent_space_group[^\n]*\n/gm, "").replace(/^_space_group_(?:name_H-M_alt|IT_number)[^\n]*\n/gm, "");
                text = text.replace(/^_space_group_magn\.[^\n]*\n/gm, "");
                text = text.replace("2 x,y,z+1/2,-1\n", "");
                if (data.tag === "bns-only") {
                    text = text.replace("loop_\n_atom_site_label", "_space_group_magn.number_BNS 1.1\nloop_\n_atom_site_label");
                }
            }
            if (data.tag === "written")
                text += "loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n1 0,0,1/2\n";
            const child = openChild(text, native);
            const table = findChild(vectors, "propagationVectors.list");
            verify(table?.visible, "The real propagation table is visible");
            const waveRows = Probe.rows(child.propagationVectors).map(row => row.vector);
            if (data.tag === "written") {
                compare(waveRows, ["0,0,1/2"], "The supplied reversing wave appears as a row");
                compare(child.derivedPropagationVector, "", "The supplied wave needs no placeholder inference");
            } else {
                compare(waveRows, [], "The authored input has no stored propagation vectors");
                if (data.tag.startsWith("identity")) {
                    compare(child.derivedPropagationVector, "0,0,0", "An exactly identical declared cell supports Gamma");
                    verify(table.defaultInfoText.includes("0,0,0"), "The empty table displays the derived Gamma wave");
                } else {
                    compare(child.derivedPropagationVector, "", "A missing parent or a different signed cell cannot supply Gamma");
                    verify(!table.defaultInfoText.includes("its parent's cell"), "The empty table gives an unresolved-wave message");
                }
            }
        }
    }
}
