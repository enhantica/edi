// live_examples: The read-only case opens an example that the app itself ships.
import "TooltipSettings.js" as TooltipSettings
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import ProjectTextAcceptance 1.0
import EasyApplication.Gui.Globals as Globals
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "ExampleProjects.js" as Examples

Item {
    width: 900
    height: 900
    Component {
        id: textFactory
        TextTab {
            width: 700
            height: 820
            underContinue: false
        }
    }
    Component {
        id: exportFactory
        ExportGroup {
            width: 700
            shown: true
        }
    }
    TestCase {
        name: "ProjectText"
        when: windowShown
        property var tab
        property int oldTheme
        property string oldToolTips
        ProjectTextProof {
            id: proof
        }
        SignalSpy {
            id: reportSaved
            signalName: "saved"
        }
        SignalSpy {
            id: saveAsAsked
            target: AppState
            signalName: "saveAsRequested"
        }
        property string oldTextShow

        function init() {
            oldTextShow = Preferences.textShow;
            Preferences.textShow = "editable";
            oldTheme = Style.Colors.theme;
            oldToolTips = TooltipSettings.level(Preferences);
            TooltipSettings.setLevel(Preferences, "All");
            Session.closeProject();
            verify(Session.openProject(proof.project()), "The independently authored two-structure text witness opens");
        }
        function cleanup() {
            if (tab)
                tab.destroy();
            tab = null;
            reportSaved.target = null;
            Session.closeProject();
            Preferences.textShow = oldTextShow;
            Style.Colors.theme = oldTheme;
            TooltipSettings.setLevel(Preferences, oldToolTips);
        }
        function openText(block) {
            tab = textFactory.createObject(parent, {
                source: block.text
            });
            verify(tab !== null, "The actual production Text tab is instantiated with a real block");
            const editor = findChild(tab, "text.view");
            verify(editor !== null, "The production Text tab exposes its real editor");
            return editor;
        }
        function applyButton() {
            const buttons = Render.descendants(tab).filter(item => typeof item.clicked === "function" && item.objectName === "text.apply");
            compare(buttons.length, 1, "The Text tab offers exactly one apply action");
            return buttons[0];
        }
        function showChoice() {
            const boxes = Render.descendants(tab).filter(item => typeof item.textAt === "function" && item.count === 2 && item.textAt(0) === "Editable" && item.textAt(1) === "Everything");
            compare(boxes.length, 1, "The Show selector offers Editable and Everything in the declared order");
            return boxes[0];
        }
        function choose(box, index) {
            box.currentIndex = index;
            box.activated(index);
        }
        function click(control) {
            verify(control.visible && control.enabled, "The requested Text-tab action is enabled and visible");
            mouseClick(control, control.width / 2, control.height / 2);
        }
        function snapshot() {
            return JSON.stringify(Probe.rows(Session.project.parameters).map(row => ({
                        name: row.path,
                        value: row.parameter ? row.parameter.value : row.value,
                        free: row.parameter ? row.parameter.free : row.free
                    })));
        }
        function test_apply_and_single_undo() {
            const block = Session.project.currentStructure;
            const editor = openText(block), apply = applyButton(), show = showChoice();
            compare(show.currentIndex, 0, "A Text tab opens with Editable selected");
            compare(editor.readOnly, false, "The default Text view permits editing");
            compare(apply.enabled, false, "Apply is disabled while the editor equals the project");
            const initial = editor.text, before = snapshot();
            verify(!/^_edi\./m.test(initial), "Editable omits the output file-header category");
            const edited = initial.replace(/(_cell\.length_[abc]\s+)\S+/g, "$1" + "5.4317");
            verify(edited !== initial, "The valid edit changes the nontrivial cell lengths");
            editor.text = edited;
            tryCompare(apply, "enabled", true, 1000, "Changing the text enables Apply");
            const applyPosition = apply.mapToItem(tab, 0, 0), showPosition = show.mapToItem(tab, 0, 0);
            verify(showPosition.x + show.width <= applyPosition.x + 1, "Editable precedes Apply in the top row");
            verify(applyPosition.y < tab.height / 5 && applyPosition.x + apply.width < tab.width / 2,
                   "Both Text controls stay at the top left");
            fuzzyCompare(apply.width, apply.height, 1, "The Text apply button is square");
            fuzzyCompare(apply.height, show.height, 1, "The Text apply button matches the Editable selector's height");
            compare(apply.fontIcon, "ed:save", "The Text action uses the application bar Save icon");
            verify(apply.highlighted, "The enabled Text action uses the Save highlight");
            compare(apply.toolTip, "Apply the text to the project. The project is not saved to disk", "The apply control explains its action");
            click(apply);
            tryCompare(block.cell.lengthA, "value", 5.4317, 1000, "A valid text edit reaches the real model");
            compare(apply.enabled, false, "Successful apply adopts the editor as the new project text");
            const after = snapshot();
            verify(after !== before, "The text edit changes observable project values");
            const control = SettingsProof.copyProject(proof.project());
            const complete = proof.structureText();
            verify(/^_edi\.schema_version[ \t]+\d+/m.test(complete), "The independent standalone file retains its declared output schema header");
            const fileEdit = complete.replace(/(_cell\.length_[abc]\s+)\S+/g, "$1" + "5.4317");
            verify(fileEdit !== complete, "The ordinary-reader control receives the same nontrivial cell edits");
            verify(SettingsProof.write(control, "structures/structure.edi", fileEdit), "The file-open control carries the same edited inputs in a complete EDI document");
            Session.project.undo();
            compare(snapshot(), before, "One undo restores every model parameter changed by one text apply");
            verify(Session.openProject(control), "The ordinary project reader opens the same edited text");
            compare(snapshot(), after, "Text apply and ordinary file open produce the same project values");
        }
        function test_invalid_edits_are_atomic_data() {
            return [
                {
                    tag: "unknown-item",
                    kind: 0
                },
                {
                    tag: "unknown-category",
                    kind: 1
                },
                {
                    tag: "invalid-number",
                    kind: 2
                },
                {
                    tag: "short-loop-row",
                    kind: 3
                },
                {
                    tag: "invalid-block-name",
                    kind: 4
                }
            ];
        }
        function test_invalid_edits_are_atomic(data) {
            const block = Session.project.currentStructure;
            const editor = openText(block), apply = applyButton();
            compare(editor.readOnly, false, "Validation is exercised through the editable Text view");
            const original = editor.text, before = snapshot(), sourceBefore = block.text.text;
            const lines = original.split("\n"), row = lines.findIndex(line => line.startsWith("Li1 "));
            verify(row >= 0, "The invalid-loop witness reaches an existing atom row");
            const short = lines.slice();
            short[row] = short[row].trim().split(/\s+/).slice(0, -1).join(" ");
            const invalid = [
                {
                    text: original + "\n_cell.unknown_length 3.5\n",
                    problem: /unknown|unrecogn|item/i
                },
                {
                    text: original + "\n_unknown_category.setting 3.5\n",
                    problem: /unknown|unrecogn|category/i
                },
                {
                    text: original.replace(/(_cell\.length_a\s+)\S+/, "$1not_a_number"),
                    problem: /number|numeric|float|length_a/i
                },
                {
                    text: short.join("\n"),
                    problem: /loop|row|column|width/i
                },
                {
                    text: original.replace(/^data_\S+/m, "data_"),
                    problem: /block|data_|name/i
                }
            ];
            const witness = invalid[data.kind];
            const warning = findChild(tab, "text.refusal");
            verify(warning !== null, "The production Text tab owns a rendered refusal label");
            compare(warning.text, "", "Each invalid input starts with a fresh tab and no stale refusal");
            verify(witness.text !== original, "Every invalid edit actually changes the input text");
            editor.text = witness.text;
            tryCompare(apply, "enabled", true, 1000, "Each invalid edit remains eligible for validation");
            click(apply);
            compare(snapshot(), before, "Refusing invalid text changes no project parameter");
            compare(block.text.text, sourceBefore, "Refusing invalid text preserves the committed block text");
            compare(editor.text, witness.text, "An invalid edit stays available for correction");
            verify(witness.problem.test(warning.text) || /\bline[ \t]+[1-9]\d*[ \t]*:[ \t]*\S+/i.test(warning.text), "The refusal identifies the invalid input by its tag/class or a source line with the reader's reason: " + warning.text);
            tryVerify(() => Render.texts(tab).includes(warning) && warning.text.trim() !== "", 1000, "The refusal is displayed in the actual Text-tab warning, not only retained in an error property; visible=" + warning.visible + ", size=" + warning.width + "x" + warning.height + ", text=" + warning.text);
        }
        function test_program_records_stay_read_only_across_Text_apply_data() {
            return [
                {tag: "le-bail", example: "pd-xray-cwl_ceo2-round-robin", block: "experiments/standard.edi", records: ["extracted_intensity"]},
                {tag: "pawley", example: "pd-xray-cwl_pbso4-lab_pawley", fixture: true, block: "experiments/lab.edi", records: ["extracted_intensity"]},
                {tag: "project-members", example: "pd-xray-cwl_ceo2-round-robin", block: "project.edi", records: ["project_experiment"]},
                {tag: "setting-transforms", example: "pd-neut-cwl_nio-d20_synthetic", block: "structures/nio.edi", records: ["space_group_magn_transforms"]},
                {tag: "instrument-records", example: "pd-xray-cwl_ceo2-round-robin_sample", fixture: true, block: "experiments/sample.edi", records: ["calculator", "instrument_file", "instrument_file_item"]},
                {tag: "calculated-widths", example: "pd-neut-cwl_lbco-hrpt", block: "experiments/hrpt.edi", records: ["instrument_profile_table"], extra: "\n_instrument_profile.kind table\n\nloop_\n_instrument_profile_table.two_theta\n_instrument_profile_table.broad_gauss_fwhm\n_instrument_profile_table.broad_lorentz_fwhm\n5 0.3 0.1\n90 0.25 0.1\n170 0.6 0.2\n"},
                {tag: "crystal-identity", example: "pd-neut-cwl_lbco-hrpt", block: "structures/lbco.edi", records: ["edi_crystal_identity"], extra: "\n_edi_crystal_identity.preserve yes\n"},
                {tag: "parent-identity", example: "pd-neut-tof_y2cugamn4o12-wish_scan-32p", block: "structures/y2cugamn4o12_137_513.edi", records: ["edi_parent_identity"]},
                // A calculated pattern of two structures lists them, so its save keeps the CIF 2.0 heading.
                {tag: "cif2-quoted-item-name", example: "pd-neut-cwl_yalo3-al2o3-spodi", block: "experiments/spodi.edi", records: ["calculator"], extra: "\n_calculator.type crysta\n", cif2: true},
                {tag: "cif2-quote-without-record", example: "pd-neut-cwl_yalo3-al2o3-spodi", block: "experiments/spodi.edi", records: ["calculator"], extra: "\n_calculator.type crysta\n", cif2: true, quoteOnly: true}
            ];
        }
        function recordedRows(text, category) {
            const item = new RegExp("^_" + category + "\\.", "im");
            const multiline = new RegExp("^_" + category + "\\.[^\\n]+\\n;[^]*?\\n;(?=\\n|$)", "im").exec(text);
            if (multiline)
                return multiline[0];
            return text.split(/\n[ \t]*\n/).filter(part => item.test(part)).map(part =>
                /^loop_\s*$/m.test(part) ? part.trim() : part.split("\n").filter(line => item.test(line)).join("\n")
            ).join("\n");
        }
        function test_program_records_stay_read_only_across_Text_apply(data) {
            Session.closeProject();
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/projects/" + data.example + "/project"));
            if (data.extra || data.cif2) {
                const held = SettingsProof.text(root, data.block).replace(/^#\\#CIF_2.0[^\n]*\n/, "");
                const heading = data.cif2 ? "#\\#CIF_2.0\n" : "";
                verify(SettingsProof.write(root, data.block, heading + held + (data.extra ?? "")), "The private input contains the authored stored record under the requested CIF grammar");
            }
            verify(Session.openProject(root), "The project file is readable with its existing stored records");
            tryVerify(() => Session.project.readyForEdit(), 25000, "The project is published and ready to accept the real Text action");
            const source = data.block === "project.edi" ? Session.project.metadataText :
                data.block.startsWith("structures/") ? Session.project.structureAt(Session.project.structureIndex(data.block.split("/")[1].replace(/\.edi$/, ""))).text : Session.project.currentExperiment.text;
            compare(source.file, data.block, "The editor is attached to the authored record's actual block");
            tab = textFactory.createObject(parent, { source });
            verify(tab, "The recorded block opens with the production Text tab");
            const editor = findChild(tab, "text.view"), apply = applyButton(), show = showChoice();
            const initial = editor.text;
            choose(show, 1);
            tryCompare(editor, "readOnly", true, 1000, "Everything shows stored records in a read-only editor");
            const original = {};
            for (const category of data.records) {
                original[category] = recordedRows(editor.text, category);
                verify(original[category].length > 0, "The original record reaches Everything: " + category);
                compare(recordedRows(initial, category), "", "Editable omits the program record: " + category);
            }
            choose(show, 0);
            if (data.cif2)
                tryVerify(() => !Session.project.calculating, 25000, "The calculation that lists the structures has ended");
            const edited = data.cif2 ? initial.replace(/^(_instrument\.name\s+)[^\n]+/m, "$1'''O' _calculator.type is literal text'''") :
                data.block === "project.edi" ? initial.replace(/^_metadata\.title[^\n]+/m, '_metadata.title "Text record witness"') :
                data.block.startsWith("structures/") ? initial.replace(/^(_cell\.length_a\s+)\S+/m, "$1" + "8.3941") :
                initial.replace(/^(_peak_profile\.cutoff_widths\s+)\S+/m, "$1" + "27");
            verify(edited !== initial, "The genuine edit changes one independent ordinary input");
            const refusal = findChild(tab, "text.refusal");
            for (const category of data.quoteOnly ? [] : data.records) {
                const tag = original[category].match(/^_[^ \t\n]+/m)[0];
                editor.text = edited + "\n\n" + original[category] + "\n";
                const firstTag = editor.text.lastIndexOf("\n" + tag);
                const line = editor.text.slice(0, firstTag + 1).split("\n").length;
                click(apply);
                tryVerify(() => refusal.text.includes("Line " + line + ": " + tag) && refusal.text.includes("cannot set it"), 3000,
                          "Typing the record is refused by name at its editor line: " + refusal.text);
                compare(source.inputText, initial, "A refused edit cannot publish another input or change the stored project");
            }
            editor.text = edited;
            click(apply);
            tryCompare(apply, "enabled", false, 5000, "The ordinary edit (including the CIF 2.0 quote control) is accepted");
            verify(source.inputText !== initial && refusal.text === "", "A real change was published without a refusal");
            choose(show, 1);
            tryCompare(editor, "readOnly", true, 1000, "The accepted edit returns to a readable Everything view");
            for (const category of data.records)
                compare(recordedRows(editor.text, category), original[category], "The accepted edit preserves all held rows and values: " + category);
        }
        function test_edit_keeps_both_propagation_vectors() {
            Session.closeProject();
            const file = "structures/parent.edi";
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/note-unlinked"));
            // Use the fixture's geometry and moment rows without entering mode editing.
            const fixture = SettingsProof.repoText("tests/fixtures/magnetic_k_set/coupled_p4_mode.edi").split("\n_iso_magneticmode_number ")[0] + "\n";
            const category = "parent_propagation_vector";
            const vectors = recordedRows(fixture, category);
            compare(vectors.trim().split("\n").slice(-2), ["1 1/2,0,0", "2 0,1/2,0"],
                    "The independent fourfold fixture declares both coupled arms");
            verify(SettingsProof.write(root, file, fixture), "The temporary project receives the fourfold structure");
            verify(Session.openProject(root), "The project opens with both propagation vectors");
            tryVerify(() => Session.project.readyForEdit(), 25000, "The fourfold structure is ready for a real Text edit");
            const editor = openText(Session.project.currentStructure), apply = applyButton(), show = showChoice();
            choose(show, 1);
            tryCompare(editor, "readOnly", true, 1000, "Everything displays the complete structure");
            compare(recordedRows(editor.text, category), vectors, "Everything displays both original propagation vectors");
            choose(show, 0);
            const before = editor.text;
            editor.text = before.replace(/^(_cell\.length_c[ \t]+)\S+/m, "$1" + "1.5");
            verify(editor.text !== before, "The Text edit changes the independent c-axis length");
            tryCompare(apply, "enabled", true, 1000, "The c-axis edit is ready for Apply");
            click(apply);
            const refusal = findChild(tab, "text.refusal");
            tryVerify(() => !apply.enabled || refusal.text !== "", 5000, "Apply responds to the c-axis edit");
            compare(refusal.text, "", "The c-axis edit is accepted without a Text refusal");
            compare(Session.project.currentStructure.text.inputText.match(/^_cell\.length_c[ \t]+([^ \t\n]+)/m)?.[1],
                    "1.5", "The accepted edit changes the actual structure");
            choose(show, 1);
            tryCompare(editor, "readOnly", true, 1000, "Everything shows the edited structure");
            compare(recordedRows(editor.text, category), vectors, "Editing c preserves both propagation vectors");
        }

        function test_everything_is_read_only() {
            tryCompare(Session.project, "calculating", false, 5000, "The calculated-data witness finishes its real model calculation");
            const experiment = Session.project.currentExperiment;
            const measured = !experiment.calculationOnly;
            const editor = openText(experiment), apply = applyButton(), show = showChoice();
            const reference = proof.dictionary();
            verify(reference.categories && reference.categories.length > 0, "The filter reference reads the captured dictionary YAML independently");
            const editableCategories = new Set((editor.text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
            verify(/^data_\S+/m.test(editor.text) && !editor.text.includes("#\\#CIF_2.0"),
                   "Editable shows CIF block text without the file header");
            verify(!/_data\.intensity_meas\b/.test(editor.text), "Editable omits measured output categories");
            choose(show, 1);
            tryCompare(editor, "readOnly", true, 1000, "Everything is view-only");
            verify(/^data_\S+/m.test(editor.text) && !editor.text.includes("#\\#CIF_2.0"),
                   "Everything shows CIF block text without the file header");
            verify(/^_experiment_type\.sample_form[ \t]+powder[ \t]*$/m.test(editor.text),
                   "The CIF Text tab writes a bare enumerated value when quoting is unnecessary");
            verify(/^_experiment_type\.beam_mode[ \t]+(["'])constant wavelength\1[ \t]*$/m.test(editor.text),
                   "The CIF Text tab quotes the beam mode containing a space");
            verify(/_data\.intensity_meas\b/.test(editor.text), "Everything includes the actual measured data");
            const dataTags = editor.text.match(/^_data\.\w+/gm) ?? [];
            for (const tag of ["_data.d_spacing", "_data.intensity_calc", "_data.intensity_bkg", "_data.calc_status", "_data.intensity_calc_nuclear"])
                verify(dataTags.includes(tag), "Everything exposes each required calculated-data column: " + tag);
            verify(!dataTags.includes("_data.intensity_calc_magnetic"), "The two nuclear structures do not add a magnetic column");
            verify(!editor.text.includes("_pd_calc.component_intensities_net"), "Everything uses the current calculated-data tags");
            const nuclear = dataTags.indexOf("_data.intensity_calc_nuclear");
            const dataStart = editor.text.indexOf(dataTags[dataTags.length - 1]) + dataTags[dataTags.length - 1].length;
            const dataBody = editor.text.slice(dataStart).replace(/^\r?\n/, "").split(/\r?\n[ \t]*\r?\n/)[0];
            const dataRows = dataBody.trim().split(/\r?\n/);
            const points = Probe.rows(Session.project.currentExperiment.pattern);
            verify(points.length > 0, "The measured-data table has real calculated rows");
            compare(dataRows.length, points.length, "Everything gives every measured point a calculated-data row");
            for (const row of dataRows) {
                const cells = row.match(/\[[^\]]*\]|\S+/g);
                verify(/^\[\s*[-+\d.eE]+\s+[-+\d.eE]+\s*\]$/.test(cells[nuclear]), "Each nuclear list contains one numeric contribution per linked structure: " + cells[nuclear]);
            }
            for (const point of points)
                verify(Math.abs(point.residual - (point.intensityMeas - point.intensityCalc)) <= 1e-12 * Math.max(1, Math.abs(point.intensityCalc)), "The measured-data residual is the observed intensity less the calculated intensity");
            const everythingCategories = new Set((editor.text.match(/^_[A-Za-z0-9_]+\./gm) ?? []).map(tag => tag.slice(1, -1)));
            verify(everythingCategories.has("experiment_type"), "Everything retains the experiment type even when measured data makes it read-only");
            // Inputs of the dictionary that only a fit, the program or an import records (edi ADR-0118).
            const recorded = ["extracted_intensity", "calculator", "crystal_identity", "edi_crystal_identity", "edi_parent_identity", "project_experiment", "parent_space_group", "space_group_magn_transforms", "instrument_file", "instrument_file_item", "instrument_profile_table"];
            for (const row of reference.categories) {
                if (!everythingCategories.has(row.id))
                    continue;
                const marks = Object.keys(row).filter(key => ["input", "output"].includes(row[key]));
                compare(marks.length, 1, "Every carried category has exactly one SDK input-or-output mark");
                const expectedEditable = row[marks[0]] === "input" && !recorded.includes(row.id) && !(measured && row.id === "experiment_type");
                compare(editableCategories.has(row.id), expectedEditable, "Editable contains exactly the input categories of Everything except what only the program records, and experiment type after measured data is loaded: " + row.id);
            }
            compare(apply.enabled, false, "Everything disables the apply action");
            let root = tab.Window.window.contentItem;
            while (root.parent)
                root = root.parent;
            const applyHint = () => Render.texts(root).some(item => item.text === "Apply the text to the project. The project is not saved to disk");
            mouseMove(root, 1, 1);
            tryVerify(() => !applyHint(), 1500, "The Apply tooltip is hidden before hovering Apply");
            mouseMove(apply, apply.width / 2, apply.height / 2);
            tryVerify(applyHint, 2500, "The Apply tooltip names the action even in Everything view");
            mouseMove(root, 1, 1);
            tryVerify(() => !applyHint(), 1500, "The Apply tooltip disappears after leaving Apply");
            const before = editor.text;
            editor.forceActiveFocus();
            keyClick(Qt.Key_A);
            compare(editor.text, before, "Keyboard input cannot change Everything text");
            choose(show, 0);
            tryCompare(editor, "readOnly", false, 1000, "Returning to Editable restores editing");
            tab.destroy();
            tab = null;
            Session.closeProject();
            const simulation = "pd-neut-cwl_lbco_simulation";
            verify(Examples.fixture(Session, simulation), "The experiment-type counterexample opens the retained calculation-only project");
            verify(Session.project.currentExperiment.calculationOnly, "The counterexample holds no measured observations");
            const simulationEditor = openText(Session.project.currentExperiment);
            compare(simulationEditor.readOnly, false, "The calculation-only counterexample opens in Editable view");
            verify(/^_experiment_type\./m.test(simulationEditor.text), "Experiment type remains editable before measured data is loaded");
        }
        function luminance(color) {
            function channel(v) {
                return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
            }
            return .2126 * channel(color.r) + .7152 * channel(color.g) + .0722 * channel(color.b);
        }
        function test_syntax_colours() {
            const editor = openText(Session.project.currentStructure);
            for (const theme of [Style.Colors.LightTheme, Style.Colors.DarkTheme]) {
                Style.Colors.theme = theme;
                const witnesses = [
                    {
                        token: "data_",
                        kind: "orange"
                    },
                    {
                        token: "_cell.length_a",
                        kind: "blue"
                    },
                    {
                        token: "_atom_site.id",
                        kind: "green"
                    },
                    {
                        token: "loop_",
                        kind: "grey"
                    }
                ];
                for (const witness of witnesses) {
                    const offset = editor.text.indexOf(witness.token);
                    verify(offset >= 0, "The syntax witness reaches each required token class");
                    let span;
                    tryVerify(() => {
                        span = proof.formats(editor).find(row => row.start <= offset && row.start + row.length > offset);
                        return span !== undefined;
                    }, 1000, "The actual text document applies a colour format to the token");
                    const c = span.color;
                    const family = witness.kind === "orange" ? c.r > c.g && c.g > c.b : witness.kind === "blue" ? c.b > c.r && c.b > c.g : witness.kind === "green" ? c.g > c.r && c.g > c.b : Math.max(c.r, c.g, c.b) - Math.min(c.r, c.g, c.b) < .04;
                    verify(family, "The rendered token uses the owner's orange, blue, green or grey colour family");
                    const a = luminance(c), b = luminance(Style.Colors.textViewBackground);
                    verify((Math.max(a, b) + .05) / (Math.min(a, b) + .05) >= 4.5, "Syntax text meets the normal-text readability ratio on each theme background");
                }
            }
        }
        function appearance() {
            const o = Session.project.structureViewOptions;
            return {
                atomView: o.atomView,
                atomScale: o.atomScale,
                adpProbability: o.adpProbability,
                colorScheme: o.colorScheme,
                showLabels: o.showLabels,
                atoms: o.atoms,
                bonds: o.bonds,
                cell: o.cell,
                axes: o.axes,
                showMoments: o.showMoments,
                momentScale: o.momentScale,
                momentForm: o.momentForm,
                momentView: o.momentView,
                polyhedra: o.polyhedra,
                polyhedraColour: o.polyhedraColour,
                polyhedraOpacity: o.polyhedraOpacity,
                polyhedraExtent: o.polyhedraExtent,
                polyhedraCentres: o.polyhedraCentres,
                polyhedraCorners: o.polyhedraCorners,
                polyhedraMaxDistance: o.polyhedraMaxDistance
            };
        }
        function compareAppearance(expected, message) {
            compare(JSON.stringify(appearance()), JSON.stringify(expected), message);
        }
        function expectGlobalViewOnDisk(project, scale) {
            tryVerify(() => {
                const record = SettingsProof.fileObservation(project, "project.edi");
                const scaleEntry = record.exists && record.text.match(/^_structure_view\.moment_scale\s+(["']?)([0-9.]+)\1\s*$/m);
                const structures = ["structure.edi", "zz_second.edi"].map(filename =>
                    SettingsProof.fileObservation(project, "structures/" + filename));
                return record.exists && scaleEntry && Number(scaleEntry[2]) === scale &&
                    structures.every(file => file.exists && !/^_structure_view\./m.test(file.text));
            }, 10000, "Save publishes the chosen scale in project.edi and clears appearance from both saved structures");
        }
        function isolatedAppearanceProject() {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/project_text/project"));
            verify(root.toString() !== "", "The authored two-structure witness is copied into a private directory");
            return root;
        }
        function test_project_appearance_survives_structure_switch_and_reopen() {
            Session.closeProject();
            const project = isolatedAppearanceProject();
            verify(Session.openProject(project), "The independent project opens with no stored appearance");
            compare(Session.project.structures.count, 2, "The witness has two actual structures to switch between");
            Session.project.currentStructureIndex = 0;
            const first = Session.project.currentStructure;
            const o = Session.project.structureViewOptions;
            const chosen = {
                atomView: "vdw",
                atomScale: .37,
                adpProbability: .63,
                colorScheme: "vesta",
                showLabels: true,
                atoms: "asymmetric",
                bonds: false,
                cell: false,
                axes: false,
                showMoments: false,
                momentScale: 1.375,
                momentForm: "spherical",
                momentView: "from_surface",
                polyhedra: true,
                polyhedraColour: "grey",
                polyhedraOpacity: .37,
                polyhedraExtent: "complete",
                polyhedraCentres: "Fe",
                polyhedraCorners: "O",
                polyhedraMaxDistance: 2.73
            };
            for (const key of Object.keys(chosen))
                o[key] = chosen[key];
            compareAppearance(chosen, "The actual project options accept the complete independent witness");
            Session.project.currentStructureIndex = 1;
            verify(Session.project.currentStructure !== first, "The actual selected structure changed");
            compareAppearance(chosen, "All appearance settings survive selecting the other structure");
            o.momentScale = 1.625;
            chosen.momentScale = 1.625;
            Session.project.currentStructureIndex = 0;
            compareAppearance(chosen, "An edit from the other structure applies to the first one too");
            const editor = openText(Session.project.currentStructure);
            verify(!/^_structure_view\./m.test(editor.text), "Project appearance is absent from the structure Text tab");
            verify(Session.save(), "The normal save writes one project appearance");
            expectGlobalViewOnDisk(project, chosen.momentScale);
            Session.closeProject();
            verify(Session.openProject(project), "The ordinary reader reopens the project appearance");
            compareAppearance(chosen, "All saved settings survive reopen before selecting any structure");
            Session.project.currentStructureIndex = 1;
            compareAppearance(chosen, "The same saved settings apply when selecting the second structure after reopen");
        }
        function test_legacy_appearance_migrates_first_structure_once() {
            Session.closeProject();
            const legacy = isolatedAppearanceProject();
            verify(!/^_structure_view\./m.test(SettingsProof.text(legacy, "project.edi")), "The old project record carries no global appearance");
            const first = "structures/structure.edi", second = "structures/zz_second.edi";
            verify(SettingsProof.write(legacy, first, SettingsProof.text(legacy, first) + "\n_structure_view.atom_view vdw\n_structure_view.atom_scale 0.43\n_structure_view.moment_scale 0.75\n"), "The first legacy structure explicitly saved its own choices, including a scale of 0.75");
            verify(SettingsProof.write(legacy, second, SettingsProof.text(legacy, second) + "\n_structure_view.atom_view ionic\n_structure_view.atom_scale 0.81\n_structure_view.moment_scale 1.875\n_structure_view.labels true\n"), "The second legacy structure saved conflicting choices");
            verify(Session.openProject(legacy), "The ordinary reader opens the older project");
            const inherited = appearance();
            compare(inherited.atomView, "vdw", "The legacy project takes the first structure's atom view");
            compare(inherited.atomScale, .43, "The legacy project takes the first structure's atom scale");
            compare(inherited.showLabels, false, "A setting that only the second legacy structure declared keeps its default");
            compare(inherited.momentScale, .75, "An explicitly saved scale of 0.75 survives the new default of one");
            Session.project.currentStructureIndex = 1;
            compareAppearance(inherited, "Selecting the conflicting legacy structure does not replace or merge its settings");
            Session.project.structureViewOptions.momentScale = 1.625;
            inherited.momentScale = 1.625;
            Session.project.currentStructureIndex = 0;
            compareAppearance(inherited, "Returning to the first structure does not reapply its original scale");
            verify(Session.save(), "The next save upgrades the legacy settings to a project record");
            expectGlobalViewOnDisk(legacy, inherited.momentScale);
            Session.closeProject();
            verify(Session.openProject(legacy), "The migrated project reopens");
            compareAppearance(inherited, "Reopening reads the migrated values and keeps the edit");
            Session.project.currentStructureIndex = 1;
            compareAppearance(inherited, "The migrated appearance stays global after another selection");
            Session.closeProject();
            const firstWithoutView = isolatedAppearanceProject();
            verify(SettingsProof.write(firstWithoutView, second, SettingsProof.text(firstWithoutView, second) + "\n_structure_view.moment_scale 1.875\n"), "Only the second structure supplies an old scale");
            verify(Session.openProject(firstWithoutView), "The older project also opens when its first structure has no settings");
            compare(Session.project.structureViewOptions.momentScale, 1, "An empty first structure uses the new default");
            Session.project.currentStructureIndex = 1;
            compare(Session.project.structureViewOptions.momentScale, 1, "The reader never falls through to the second structure's stored scale");
        }
        function test_scattering_lengths_save_only_user_overrides() {
            Session.project.currentStructureIndex = 0;
            const lengths = Session.project.currentStructure.scatteringLengths;
            compare(lengths.count, 0, "Built-in scattering tables create no user override rows");
            lengths.append();
            verify(lengths.setTypeSymbol(0, "Li"), "The override witness chooses an actual element");
            verify(lengths.setLengthFm(0, 12.3456), "The override witness supplies a nondefault value in femtometres");
            Ui.saveProject(this, Session, "The normal project save persists user scattering overrides");
            tryVerify(() => {
                const file = SettingsProof.fileObservation(proof.project(), "structures/structure.edi");
                return file.exists && /_scattering_length\./.test(file.text) &&
                    /^Li\s+12\.3456\s*$/m.test(file.text);
            }, 10000, "Save publishes the authored lithium override before closing");
            Session.closeProject();
            verify(Session.openProject(proof.project()), "The ordinary reader reopens the saved scattering override");
            const rows = Probe.rows(Session.project.currentStructure.scatteringLengths);
            compare(rows.length, 1, "Only the one user override is written rather than the built-in table");
            compare(rows[0].typeSymbol, "Li", "The override retains its declared element");
            compare(rows[0].lengthFm, 12.3456, "The user override survives save and reopen in femtometres");
            Session.project.currentStructureIndex = 1;
            compare(Session.project.currentStructure.scatteringLengths.count, 0, "A scattering override belongs only to its structure");
        }
        function test_exact_classic_archive_opens_and_saves() {
            const archive = proof.classicArchive();
            verify(archive.toString() !== "", "An independent classic writer creates the exact-count archive");
            compare(proof.archiveMembers(archive).length, 65535, "The independent archive really has the exact classic file count");
            Session.closeProject();
            verify(Session.openProject(archive), "A classic ZIP with exactly 65535 files is a valid project archive: " + Session.lastError);
            verify(Session.save(), "The normally opened classic-limit archive saves to its location");
            compare(proof.archiveMembers(archive).length, 65535, "Saving retains all regular members at the exact classic count boundary");
            Session.closeProject();
            verify(Session.openProject(archive), "The saved classic-limit project archive reopens");
            compare(Session.project.structures.count, 2, "The count boundary preserves both structures through save and reopen");
        }
        function test_report_is_written_inside_opened_zip() {
            const archive = proof.classicArchive(12);
            Session.closeProject();
            verify(Session.openProject(archive), "The report witness opens an independently written ZIP project");
            const report = Session.project.report;
            report.writesHtml = true;
            report.writesPdf = false;
            tab = exportFactory.createObject(parent, {
                report: report
            });
            verify(tab !== null, "The production report Export group loads for the ZIP project");
            tab.collapsed = false;
            reportSaved.target = report;
            reportSaved.clear();
            const save = findChild(tab, "report.save");
            tryVerify(() => save !== null && save.enabled && Ui.exposed(save), 2000,
                "The default-folded Export group is expanded before pressing Save report");
            const point = Ui.clickPoint(save);
            mouseClick(save, point.x, point.y);
            tryCompare(reportSaved, "count", 1, 5000, "Save report publishes a finished report");
            const members = proof.archiveMembers(archive);
            verify(members.some(name => /^reports\/.+\.html$/.test(name)), "Save report rewrites the opened ZIP with its HTML under reports");
            Session.closeProject();
            verify(Session.openProject(archive), "The ZIP project still opens after report publication");
        }
        function test_report_asks_for_location_data() {
            return [
                {
                    tag: "bundled",
                    readonlyZip: false
                },
                {
                    tag: "readonly-zip",
                    readonlyZip: true
                }
            ];
        }
        function test_report_asks_for_location(data) {
            Session.closeProject();
            if (data.readonlyZip) {
                const archive = proof.classicArchive(12);
                verify(proof.readOnlyArchive(archive), "The report witness removes write permission from its ZIP");
                verify(Session.openProject(archive), "A read-only ZIP still opens for viewing");
            } else {
                const example = "pd-neut-cwl_lbco-hrpt";
                verify(Examples.openPublished(this, Session, example), "The report witness opens a real bundled example");
                Examples.waitForOpen(this, Session, example);

            }
            verify(Session.needsSaveAs, "The opened project has no writable destination under ADR-0052");
            const report = Session.project.report;
            report.writesHtml = true;
            report.writesPdf = false;
            tab = exportFactory.createObject(parent, {
                report: report
            });
            verify(tab !== null, "The real Export group opens for a project without a writable destination");
            tab.collapsed = false;
            const save = findChild(tab, "report.save");
            tryVerify(() => save !== null && save.enabled && Ui.exposed(save), 2000,
                "The default-folded Export group is expanded before pressing Save report");
            saveAsAsked.clear();
            reportSaved.target = report;
            reportSaved.clear();
            const point = Ui.clickPoint(save);
            mouseClick(save, point.x, point.y);
            tryCompare(saveAsAsked, "count", 1, 5000, "Save report asks for a location when the opened source cannot be rewritten");
            compare(reportSaved.count, 0, "Reports are not published at an unchosen substitute location");
        }

        function test_current_file_limit_refuses_occupancy_atomically() {
            const block = Session.project.currentStructure;
            const editor = openText(block), apply = applyButton();
            const before = snapshot();
            const original = editor.text;
            const lines = editor.text.split("\n");
            const header = lines.indexOf("_atom_site.occupancy");
            verify(header >= 0, "The independent Text-tab witness has an occupancy column");
            let first = header;
            while (first < lines.length && lines[first].startsWith("_")) first++;
            let start = header;
            while (start > 0 && lines[start-1].startsWith("_")) start--;
            const tokens = lines[first].trim().split(/\s+/);
            tokens[header-start] = "1.5";
            lines[first] = tokens.join(" ");
            editor.text = lines.join("\n");
            tryCompare(apply, "enabled", true, 1000, "An out-of-range occupancy edit reaches the real Apply action");
            click(apply);
            compare(snapshot(), before, "A limit violation in the applied file leaves every parameter unchanged");
            const warning = findChild(tab, "text.refusal");
            verify(warning !== null && /occupancy/i.test(warning.text), "The current Text tab names its own occupancy limit refusal");
            verify(/1|range|limit/i.test(warning.text), "The current-file refusal explains the admissible occupancy range");
            const posted = () => Probe.rows(Session.loadWarnings).filter(row => /occupancy/i.test(String(row.message))).length;
            compare(posted(), 1, "The refused edit is posted once in Messages while it stands");
            editor.text = original;
            tryCompare(warning, "text", "", 1000, "Typing the file's own text back clears the refusal in the tab");
            compare(posted(), 0, "The refusal leaves Messages with the edit it refused");
        }
        function test_other_file_limit_posts_once_without_blocking_apply() {
            Session.closeProject();
            const location = SettingsProof.copyProject(proof.project());
            const path = "structures/zz_second.edi";
            const initial = SettingsProof.text(location, path);
            const lines = initial.split("\n");
            const header = lines.indexOf("_atom_site.occupancy");
            verify(header >= 0, "The other structure has an independently bounded occupancy column");
            let first = header, start = header;
            while (first < lines.length && lines[first].startsWith("_")) first++;
            while (start > 0 && lines[start-1].startsWith("_")) start--;
            const row = lines[first].trim().split(/\s+/);
            row[header-start] = "1.5";
            lines[first] = row.join(" ");
            const changed = lines.join("\n");
            verify(changed !== initial, "The other-file witness declares an independently invalid occupancy above one in another file");
            verify(SettingsProof.write(location, path, changed), "The disposable project retains an out-of-range item in the other structure file");
            verify(Session.openProject(location), "A project with a warning-only parameter limit can open for correction");
            const block = Session.project.currentStructure;
            const editor = openText(block), apply = applyButton();
            const edited = editor.text.replace(/(_cell.length_a\s+)\S+/, "$1" + "5.4317");
            verify(edited !== editor.text, "The current-file edit changes a valid lattice constant");
            for (const value of ["5.4317", "5.4318"]) {
                editor.text = editor.text.replace(/(_cell.length_a\s+)\S+/, "$1" + value);
                tryCompare(apply, "enabled", true, 1000, "An unrelated other-file warning leaves the Structure Apply available");
                click(apply);
                tryCompare(block.cell.lengthA, "value", Number(value), 1000, "A warning from another file cannot block a valid current-file Text apply");
                compare(findChild(tab, "text.refusal").text, "", "The current Text tab does not display another file's warning as its refusal");
                const warnings = Probe.rows(Session.loadWarnings).filter(row => /occupancy/i.test(String(row.message)));
                compare(warnings.length, 1, "Repeated valid applies retain the other-file occupancy warning exactly once in Messages");
            }
        }
    }
}
