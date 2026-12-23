// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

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
            verify(Session.save(), "The transformed project saves in its native format");
            Session.closeProject();
            verify(Session.openProject(copy), "The transformed project reopens: " + Session.lastError);
            const project = Session.project;
            const pattern = project.currentExperiment.pattern;
            tryVerify(() => !project.calculating && !pattern.stale, 15000, "The reopened project calculates before comparison");
            // The project writer serializes cell and site values to six significant digits.
            assertPatternEquals(pattern, original, 2e-4, "The reopened pattern agrees within the six-digit serialization bound");
            return project;
        }

        function test_type_iv_setting_carries_directional_broadening() {
            const example = Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project");
            const copy = SettingsProof.copyProject(example);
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
            compare(terms.S004, 16, "The a-axis quartic follows the basis permutation into c");
            compare(terms.S400, 7, "The c-axis quartic follows the basis permutation into a");
            assertPatternEquals(pattern, original, 1e-6, "The transformed in-memory pattern agrees point by point");
            reopenSavedPattern(copy, original);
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
            const example = Qt.resolvedUrl("../../../docs/user/cli/" + data.folder + "/project");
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
