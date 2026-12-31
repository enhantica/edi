// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "SaveOutcome.js" as SaveOutcome

Item {
    TestCase {
        name: "MagneticToCrystal"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        function dataLoop(text, category) {
            for (const section of text.split(/^loop_\s*$/m).slice(1)) {
                const lines = section.trim().split(/\r?\n/);
                if (!lines[0].startsWith(category + "."))
                    continue;
                const keys = [];
                while (lines.length && lines[0].startsWith("_"))
                    keys.push(lines.shift().trim().split(".")[1]);
                const rows = [];
                for (const line of lines) {
                    const words = line.trim().match(/"[^"]*"|'[^']*'|\S+/g) ?? [];
                    if (words.length !== keys.length || words[0].startsWith("_"))
                        break;
                    rows.push(words);
                }
                return {
                    keys,
                    rows
                };
            }
            return {
                keys: [],
                rows: []
            };
        }

        function densities(structure) {
            const cell = structure.cell;
            const cosines = [cell.angleAlpha, cell.angleBeta, cell.angleGamma].map(angle => Math.cos(angle.value * Math.PI / 180));
            const [a, b, g] = cosines;
            const volume = cell.lengthA.value * cell.lengthB.value * cell.lengthC.value * Math.sqrt(1 + 2 * a * b * g - a * a - b * b - g * g);
            const {
                keys,
                rows
            } = dataLoop(structure.text.text, "_atom_site");
            const element = keys.indexOf("type_symbol");
            const multiplicity = keys.indexOf("multiplicity");
            const occupancy = keys.indexOf("occupancy");
            verify(volume > 0, "The structure has a finite positive cell volume");
            verify(rows.length > 0, "The structure stores at least one populated site");
            verify(element >= 0 && multiplicity >= 0 && occupancy >= 0, "The atom loop gives the population of each occupied site");
            const result = {};
            for (const row of rows) {
                const symbol = row[element];
                const n = Number.parseFloat(row[multiplicity]) * Number.parseFloat(row[occupancy]);
                result[symbol] = (result[symbol] ?? 0) + n / volume;
            }
            return result;
        }

        function zeroMomentRows(text) {
            const {
                keys,
                rows
            } = dataLoop(text, "_atom_site_moment");
            verify(rows.length > 0, "The example supplies a moment loop for the nuclear control");
            const original = text;
            for (const row of rows) {
                const changed = row.map((field, index) => /^(?:crystalaxis_[xyz]|spherical_modulus)$/.test(keys[index]) ? "0" : field);
                const escaped = row.map(field => field.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"));
                text = text.replace(new RegExp("^[ \\t]*" + escaped.join("[ \\t]+") + "[ \\t]*$", "m"), changed.join(" "));
            }
            verify(text !== original, "The saved nuclear control differs from the magnetic moment input");
            return text;
        }

        function assertPatternEquals(pattern, original, relativeTolerance, requirement) {
            compare(pattern.calculationError, "", "The transformed model still calculates");
            const result = Probe.rows(pattern).map(row => row.intensityCalc);
            compare(result.length, original.length, "Conversion preserves the pattern grid");
            const included = original.filter(Number.isFinite);
            verify(included.some(value => value > 0), "The control has a nonzero pattern");
            const scale = Math.max(...included);
            for (let point = 0; point < original.length; ++point) {
                if (Number.isFinite(original[point]))
                    fuzzyCompare(result[point], original[point], relativeTolerance * scale, requirement);
            }
        }

        function reopenSavedPattern(copy, original) {
            SaveOutcome.verifySave(this, Session, () => Session.save(), "The transformed project saves in its native format");
            Session.closeProject();
            verify(Session.openProject(copy), "The transformed project reopens: " + Session.lastError);
            const project = Session.project;
            const pattern = project.currentExperiment.pattern;
            tryVerify(() => !project.calculating && !pattern.stale, 15000, "The reopened project calculates before comparison");
            // The project writer serializes cell and site values to six significant digits.
            assertPatternEquals(pattern, original, 2e-4, "The reopened pattern agrees within the six-digit serialization bound");
            return project;
        }

        // The example ties two components of its moment; the structures written here have other moments.
        function copyOfNiOWithoutItsRelation() {
            const copy = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_nio-d20_synthetic"));
            const text = SettingsProof.text(copy, "analysis/analysis.edi"), settings = text.split("loop_")[0];
            verify(settings !== text, "The example relates two components of its moment");
            verify(SettingsProof.write(copy, "analysis/analysis.edi", settings), "The copy keeps the settings without the relation");
            return copy;
        }
        function writeAlternateTypeIVStructure(copy) {
            const structure = `
data_nio
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_space_group_magn.number_BNS 1.3
_cell.length_a 8
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_space_group_magn_transforms.id
_space_group_magn_transforms.Pp_abc
_space_group_magn_transforms.source
1 c,-b,a;0,0,0 BNS
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
2 x+1/2,y,z,-1
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
Co1 Co a Biso 0.21 0.17 0.31 1 0.4
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
Co1 0.7 1.3 -0.4
loop_
_magnetic_form_factor.type_symbol
_magnetic_form_factor.ion
_magnetic_form_factor.j2_coefficient
Co Co2+ 0
`.trim();
            verify(SettingsProof.write(copy, "structures/nio.edi", structure), "The alternate type IV basis is written to the project copy");
        }

        function test_type_iv_setting_carries_directional_broadening() {
            const copy = copyOfNiOWithoutItsRelation();
            writeAlternateTypeIVStructure(copy);
            const directional = `
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.size_axial_form
_microstructure.size_index_h
_microstructure.size_index_k
_microstructure.size_index_l
_microstructure.strain_model
_microstructure.strain_mixing
nio uniaxial spheroid 1 0 0 stephens 0.4
loop_
_microstructure_size_coefficient.structure_id
_microstructure_size_coefficient.basis_label
_microstructure_size_coefficient.value
nio D_perp 0.1
nio D_par 0.3
loop_
_microstructure_strain_coefficient.structure_id
_microstructure_strain_coefficient.basis_label
_microstructure_strain_coefficient.value
nio S400 16
nio S040 4
nio S004 7
`;

            const experiment = "experiments/d20.edi";
            verify(SettingsProof.write(copy, experiment, SettingsProof.text(copy, experiment) + directional), "The copied bank contains explicit nonzero directional size and strain");
            verify(Session.openProject(copy), "The alternate setting and its directional broadening load: " + Session.lastError);
            const project = Session.project;
            const bank = project.currentExperiment;
            const pattern = bank.pattern;
            tryVerify(() => !project.calculating && !pattern.stale, 15000, "The directionally broadened pattern calculates before the setting edit");
            compare(pattern.calculationError, "", "The original setting is evaluable");
            const original = Probe.rows(pattern).map(row => row.intensityCalc);

            const magnetic = project.structureAt(0);
            const setting = magnetic.magneticSettings.indexOf("a,b,c;0,0,0");
            verify(setting >= 0, "The magnetic setting menu offers the standard basis");
            verify(magnetic.chooseMagneticSetting(setting), magnetic.magneticGroupRefusal);
            tryVerify(() => !project.calculating && !pattern.stale, 15000, "The directionally broadened pattern recalculates in the new setting");
            const {
                keys,
                rows
            } = dataLoop(bank.text.text, "_microstructure");
            const axis = ["size_index_h", "size_index_k", "size_index_l"].map(key => Math.abs(Number(rows[0][keys.indexOf(key)])));
            compare(axis, [0, 0, 1], "The signed a-to-c axis permutation carries the uniaxial size axis");
            const strain = dataLoop(bank.text.text, "_microstructure_strain_coefficient");
            const terms = {};
            for (const row of strain.rows)
                terms[row[strain.keys.indexOf("basis_label")]] = Number(row[strain.keys.indexOf("value")]);
            verify(Math.abs(terms.S004 / (16 * 4e-12) - 1) < 1e-10, "The a-axis quartic follows the basis permutation into c in plain units");
            verify(Math.abs(terms.S400 / (7 * 4e-12) - 1) < 1e-10, "The c-axis quartic follows the basis permutation into a in plain units");
            assertPatternEquals(pattern, original, 1e-6, "The transformed in-memory pattern agrees point by point");
            reopenSavedPattern(copy, original);
        }

        function indexedReflection(project) {
            const reflection = dataLoop(project.currentExperiment.text.text, "_special_reflection");
            compare(reflection.rows.length, 1, "The active bank retains the single authored special reflection");
            const row = reflection.rows[0];
            return ["index_h", "index_k", "index_l", "broad_lorentz_gamma_0"].map(key => Number(row[reflection.keys.indexOf(key)]));
        }

        function test_indexed_reflection_survives_history_data() {
            return [
                {
                    tag: "Crystal",
                    changeSetting: false,
                    before: [2, 2, 6, 27],
                    // Without moments the atoms form C 2/m, whose axes in the 8.35 A cube are a = (1/4,1/4,1/2),
                    // b = (1/4,-1/4,0), c = (0,0,1/2) up to a common sign: h = a.(2,2,6) = 4, k = 0, l = 3.
                    after: [-4, 0, -3, 27]
                },
                {
                    tag: "TypeIVSetting",
                    changeSetting: true,
                    before: [2, 1, 3, 27],
                    after: [3, -1, 2, 27]
                }
            ];
        }

        function test_indexed_reflection_survives_history(data) {
            const copy = copyOfNiOWithoutItsRelation();
            if (data.changeSetting)
                writeAlternateTypeIVStructure(copy);
            else {
                const file = "structures/nio.edi";
                verify(SettingsProof.write(copy, file, zeroMomentRows(SettingsProof.text(copy, file))), "The Crystal route begins with a zero-moment NiO supercell");
            }
            // h transforms by the dual basis: (h,k,l)/2 for NiO, and (l,-k,h) for c,-b,a.
            const bank = `data_d20
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.beam_mode "time-of-flight"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_experiment_type.polarisation unpolarised
_peak_profile.function tof_jorgensen_von_dreele
_peak_profile.cutoff_widths 18
_instrument.setup_twotheta_bank 90
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 5000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_instrument_profile.rise_alpha_0 0.02
_instrument_profile.rise_alpha_1 0.1
_instrument_profile.decay_beta_0 0.004
_instrument_profile.broad_gauss_sigma_0 0
_instrument_profile.broad_gauss_sigma_1 0
_instrument_profile.broad_gauss_sigma_2 50
_instrument_profile.broad_lorentz_gamma_0 0
_instrument_profile.broad_lorentz_gamma_1 0
_instrument_profile.broad_lorentz_gamma_2 0
_instrument_profile.decay_beta_1 0.05
_calculator.type crysta
loop_
_linked_structure.structure_id
_linked_structure.scale
nio 1
loop_
_special_reflection.structure_id
_special_reflection.index_h
_special_reflection.index_k
_special_reflection.index_l
_special_reflection.broad_lorentz_gamma_0
nio ${data.before.join(" ")}
loop_
_data.time_of_flight
_data.intensity_meas
_data.intensity_meas_su
3000 0 1
4000 0 1
5000 0 1
6000 0 1
7000 0 1
8000 0 1
9000 0 1
10000 0 1
`;

            verify(SettingsProof.write(copy, "experiments/d20.edi", bank), "The authored TOF bank carries one indexed special width");
            verify(Session.openProject(copy), "The indexed magnetic project opens: " + Session.lastError);
            const project = Session.project;
            tryVerify(() => !project.calculating, 15000, "The authored magnetic bank finishes loading");
            compare(indexedReflection(project), data.before, "The original indices and coefficient match the written row");
            const structure = project.structureAt(0);
            if (data.changeSetting) {
                const standard = structure.magneticSettings.indexOf("a,b,c;0,0,0");
                verify(standard >= 0, "The type IV selector offers the standard basis");
                verify(structure.chooseMagneticSetting(standard), structure.magneticGroupRefusal);
            } else {
                verify(structure.setMagnetic(false), structure.magneticGroupRefusal);
            }
            compare(indexedReflection(project), data.after, "The edit keeps the reflection and coefficient in the transformed indices");
            project.undo();
            compare(indexedReflection(project), data.before, "Undo restores the original indices and coefficient");
            project.redo();
            compare(indexedReflection(project), data.after, "Redo restores the transformed indices and coefficient");
            SaveOutcome.verifySave(this, Session, () => Session.save(), "The project saves after redoing the reflection transform");
            Session.closeProject();
            verify(Session.openProject(copy), "The edited magnetic project reopens: " + Session.lastError);
            compare(indexedReflection(Session.project), data.after, "The reopened file retains the transformed indices and coefficient");
        }

        function test_same_axes_crystal_keeps_written_relation() {
            const copy = copyOfNiOWithoutItsRelation();
            // The signed 4c orbit is in the standard Pnma axes. The chosen site is
            // (-x, y + 1/2, -z) from the table's other representative.
            const structure = `data_nio
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_parent_space_group.name_H-M_alt 'P n m a'
_parent_space_group.IT_number 62
_parent_space_group.child_transform_Pp_abc a,b,c;0,0,0
_cell.length_a 5.42
_cell.length_b 6.12
_cell.length_c 7.18
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
2 -x+1/2,-y,z+1/2,+1
3 x+1/2,-y+1/2,-z+1/2,+1
4 -x,y+1/2,-z,+1
5 -x,-y,-z,+1
6 x+1/2,y,-z+1/2,+1
7 -x+1/2,y+1/2,z+1/2,+1
8 x,-y+1/2,z,+1
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
A Ni a 0.279 0.75 0.985 1 0.3 Biso
B O a 0.16 0.34 0.32 1 0.4 Biso
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
A 0 0 0
`;

            const analysis = `_edi.schema_version 3
_fitting_mode.type single
loop_
_alias.id
_alias.parameter_unique_name
moved nio.atom_site.A.fract_x
held nio.atom_site.B.fract_z
loop_
_constraint.expression
"held = 0.2 + 0.5*moved"
`;

            verify(SettingsProof.write(copy, "structures/nio.edi", structure), "The magnetic file gives the physical orbit in the original axes");
            verify(SettingsProof.write(copy, "analysis/analysis.edi", analysis), "The old analysis relates B's z to A's written x");
            verify(Session.openProject(copy), "The operator-defined same-axes witness opens: " + Session.lastError);
            const project = Session.project;
            const source = project.structureAt(0);
            tryVerify(() => !project.calculating, 15000, "The relation is evaluated in the magnetic project before the edit");
            verify(source.magnetic, "The starting project uses the signed operations");
            const site = (model, label) => Probe.rows(model.atomSites).find(row => row.label === label);
            fuzzyCompare(site(source, "A").fractX.value, 0.279, 1e-8, "Before the conversion the alias sees the authored image");
            tryVerify(() => Math.abs(site(source, "B").fractZ.value - 0.3395) < 1e-8, 15000, "Before the conversion the relation gives 0.2 + 0.5*0.279");
            const edges = [source.cell.lengthA.value, source.cell.lengthB.value, source.cell.lengthC.value];
            const relations = model => ["_alias", "_constraint"].map(category => dataLoop(model.analysis.text.text, category).rows);
            const writtenRelations = relations(project);
            compare(writtenRelations[0].length, 2, "Both written aliases resolve on opening");
            compare(writtenRelations[1].length, 1, "The original affine constraint is active");
            verify(source.setMagnetic(false), "A referenced site can switch to Crystal in the same axes: " + source.magneticGroupRefusal);
            compare(source.magnetic, false, "The accepted edit changes the kind to Crystal");
            compare([source.cell.lengthA.value, source.cell.lengthB.value, source.cell.lengthC.value], edges, "The conventional Pnma setting keeps all three written axes");
            tryVerify(() => !project.calculating, 15000, "The carried relation is evaluated after the edit");
            const writtenSite = model => {
                const position = site(model, "A");
                return [position.fractX.value, position.fractY.value, position.fractZ.value];
            };
            compare(writtenSite(source), [0.279, 0.75, 0.985], "The accepted Crystal edit leaves the referenced site at the exact written image");
            compare(relations(project), writtenRelations, "Both aliases and their constraint keep the original parameter meanings");
            fuzzyCompare(site(source, "B").fractZ.value, 0.3395, 1e-8, "The Crystal edit keeps B at the value prescribed by the written relation");
            SaveOutcome.verifySave(this, Session, () => Session.save(), "The accepted same-axes conversion can be saved");
            Session.closeProject();
            verify(Session.openProject(copy), "The same-axes Crystal project reopens: " + Session.lastError);
            const reopened = Session.project;
            tryVerify(() => !reopened.calculating, 15000, "The original relation evaluates after reopening");
            compare(writtenSite(reopened.structureAt(0)), [0.279, 0.75, 0.985], "The saved Crystal retains the exact written site image");
            compare(relations(reopened), writtenRelations, "The reopened Crystal retains the original relation and both aliases");
            fuzzyCompare(site(reopened.structureAt(0), "B").fractZ.value, 0.3395, 1e-6, "The written relation still describes B's original physical coordinate");
        }

        SignalSpy {
            id: parentMessages
            signalName: "information"
        }

        function test_same_cell_magnetic_edit_checks_parent_data() {
            return [
                {
                    tag: "parent-lacks-inversion",
                    parent: "P 1",
                    number: "1",
                    replaced: true
                },
                {
                    tag: "parent-holds-inversion",
                    parent: "P -1",
                    number: "2",
                    replaced: false
                }
            ];
        }

        function test_same_cell_magnetic_edit_checks_parent(data) {
            const copy = copyOfNiOWithoutItsRelation();
            // The Crystal file names a parent and gives no child transform. P 1 has no inversion, so it cannot be the
            // parent of the grey group that Magnetic builds from P -1 in this same cell.
            const structure = `data_nio
_edi.schema_version 3
_space_group.name_h_m 'P -1'
_parent_space_group.name_H-M_alt '${data.parent}'
_parent_space_group.IT_number ${data.number}
_cell.length_a 5.42
_cell.length_b 6.12
_cell.length_c 7.18
_cell.angle_alpha 81
_cell.angle_beta 97
_cell.angle_gamma 108
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
A Ni i 0.279 0.715 0.385 1 0.3 Biso
B O i 0.16 0.34 0.32 1 0.4 Biso
`;

            verify(SettingsProof.write(copy, "structures/nio.edi", structure), "The Crystal file declares its parent without a child transform");
            verify(Session.openProject(copy), "The Crystal structure with a declared parent opens: " + Session.lastError);
            const project = Session.project;
            const source = project.structureAt(0);
            tryVerify(() => !project.calculating, 15000, "The Crystal pattern is calculated before the edit");
            compare(source.magnetic, false, "The starting structure is Crystal");
            const crystalText = source.text.text;
            const parentRow = new RegExp("^_parent_space_group\\.IT_number\\s+" + data.number + "\\s*$", "im");
            verify(parentRow.test(crystalText), "Opening keeps the declared parent");

            parentMessages.target = project;
            parentMessages.clear();
            verify(source.setMagnetic(true), "The P -1 structure can become Magnetic: " + source.magneticGroupRefusal);
            compare(source.parentGroup.it_number, "2", "The parent of the grey P -1 group in the same cell is P -1");
            const told = parentMessages.signalArguments.map(row => String(row[0])).filter(text => /parent/i.test(text));
            compare(told.length, data.replaced ? 1 : 0, "Messages reports a replaced parent once and is silent for one that stays");
            if (data.replaced) {
                const names = told[0].match(/P -?1(?!\d)/g) ?? [];
                verify(names.includes("P 1") && names.includes("P -1"), "The message names the old and the new parent: " + told[0]);
            }
            parentMessages.target = null;

            project.undo();
            tryVerify(() => !project.calculating, 15000, "The pattern of the restored structure is calculated");
            tryVerify(() => project.structureAt(0).text.text.length === crystalText.length, 2000, "The text shows the restored structure");
            compare(project.structureAt(0).text.text, crystalText, "One Undo restores the Crystal text and its declared parent");
            project.redo();
            verify(project.structureAt(0).magnetic, "Redo makes the structure Magnetic again");
            compare(project.structureAt(0).parentGroup.it_number, "2", "Redo restores the parent that holds the group");
            SaveOutcome.verifySave(this, Session, () => Session.save(), "The Magnetic structure is saved");
            Session.closeProject();
            verify(Session.openProject(copy), "The Magnetic structure reopens: " + Session.lastError);
            verify(Session.project.structureAt(0).magnetic, "The reopened structure is Magnetic");
            compare(Session.project.structureAt(0).parentGroup.it_number, "2", "The reopened project keeps the parent that holds the group");
        }

        function test_crystal_preserves_zero_moment_structure_data() {
            return [
                {
                    tag: "NiO",
                    structure: "nio",
                    folder: "pd-neut-cwl_nio-d20_synthetic",
                    parent: 225
                },
                {
                    tag: "Ho2BaNiO5",
                    structure: "Ho2BaNiO5_14_80",
                    folder: "pd-neut-cwl_ho2banio5-d1b",
                    parent: 71
                },
                {
                    tag: "Ho2BaCuO5",
                    structure: "Ho2BaCuO5",
                    folder: "pd-neut-tof_ho2bacuo5-wish",
                    parent: 62
                },
                {
                    tag: "CeB6",
                    structure: "ceb6_55_360",
                    folder: "pd-neut-cwl_ceb6-d20",
                    parent: 221
                }
            ];
        }

        function test_crystal_preserves_zero_moment_structure(data) {
            const example = ExampleRoots.fixedUrl(data.folder + "/project");
            const copy = SettingsProof.copyProject(example);
            const file = "structures/" + data.structure + ".edi";
            const originalText = SettingsProof.text(copy, file);
            // The nuclear control has no mode basis that could regenerate a nonzero moment.
            const nuclearText = originalText.replace(/^_iso_magneticmode_number[^\n]*\n/gm, "").replace(/^loop_[ \t]*\r?\n(?:_iso_magneticmode[^\n]*\n)+(?:[^_\s][^\n]*\n)+/gm, "");
            verify(SettingsProof.write(copy, file, zeroMomentRows(nuclearText)), "The nuclear control is saved with each magnetic moment set to zero");
            verify(Session.openProject(copy), "The bundled nuclear control opens: " + Session.lastError);
            const project = Session.project;
            let source = null;
            let index = 0;
            for (; index < project.structures.count; ++index) {
                source = project.structureAt(index);
                if (source.magnetic)
                    break;
            }
            verify(source && source.magnetic, "The example contains the magnetic structure to convert");
            compare(Number(source.parentGroup.it_number), data.parent, "The example uses its documented parent group");
            verify(source.atomSites.count > 0, "The magnetic control has populated atomic sites");
            const before = densities(source);
            const pattern = project.currentExperiment.pattern;
            tryVerify(() => !project.calculating && !pattern.stale, 15000, "The magnetic nuclear control calculates before the edit");
            compare(pattern.calculationError, "", "The source pattern is evaluable");
            const original = Probe.rows(pattern).map(row => row.intensityCalc);

            // The Structure menu's confirmed Crystal action calls this view-model entry point.
            if (!source.setMagnetic(false)) {
                verify(data.tag !== "NiO", "The established nickel-oxide parent cell is representable");
                verify(source.magneticGroupRefusal.length > 0, "An unavailable conversion explains its refusal");
                compare(densities(source), before, "A refusal preserves the original composition");
                return;
            }

            tryCompare(source, "magnetic", false, 2000, "The accepted edit changes the structure type");
            verify(source.atomSites.count > 0, "The converted crystal retains populated atomic sites");
            const after = densities(source);
            compare(Object.keys(after).sort(), Object.keys(before).sort(), "The edit preserves the species inventory");
            for (const symbol of Object.keys(before))
                fuzzyCompare(after[symbol], before[symbol], 1e-6 * before[symbol], "The parent transform preserves the occupied population per unit volume");
            tryVerify(() => !project.calculating && !pattern.stale, 15000, "The Crystal result is recalculated");
            assertPatternEquals(pattern, original, 1e-6, "The converted in-memory pattern agrees point by point");
            const reopened = reopenSavedPattern(copy, original).structureAt(index);
            compare(reopened.magnetic, false, "The saved structure reopens as a crystal");
            const saved = densities(reopened);
            compare(Object.keys(saved).sort(), Object.keys(before).sort(), "The saved crystal retains the species inventory");
            for (const symbol of Object.keys(before))
                fuzzyCompare(saved[symbol], before[symbol], 2e-4 * before[symbol], "The reopened population agrees within the six-digit serialization bound");
        }
    }
}
