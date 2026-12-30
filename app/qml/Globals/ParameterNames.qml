// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// A parameter's iconified name on the Analysis page, as easydiffractionbeta's shortest name with icons and
// pretty labels (Globals/Proxies.qml paramName; ADR-0017 §8), as the pieces of one
// IconLine (§10): the block's icon in the block's colour; the category's icon, for an atom site in its element's
// colour; the row (an atom's label, a loop row's number) in the category icon's colour; the parameter's icon;
// then its short name, never bold.
QtObject {
    id: names

    // A block's icon, as the block tables show it: a structure's own by its index (edi ADR-0084 §7), else its kind's.
    function blockIcon(kind, index) {
        return ApplicationInfo.nameBlockIcon(kind, index);
    }

    // The reviewed category icons are shared by sidebar groups and Analysis name segments.
    readonly property var categoryIcons: ({
            "absorption": "ed:absorption",
            "alias": "ed:aliases",
            "atom_site": "ed:atom-sites",
            "atom_site_aniso": "ed:atomic-displacement",
            "atom_site_moment": "ed:magnetic-moments",
            "atom_type_scat": "ed:magnetic-form-factors",
            "background": "ed:background",
            "background_estimate": "ed:background",
            "calculator": "ed:calculate",
            "cell": "ed:cell",
            "constraint": "ed:constraints",
            "correlation_chart": "ed:correlations-full",
            "data": "ed:measured-data",
            "data_calc": "ed:pattern",
            "data_range": "ed:horizontal-resize",
            "data_source": "ed:data-source",
            "evolution_chart": "ed:evolution",
            "excluded_reflection": "ed:eraser",
            "excluded_region": "ed:eraser",
            "expanded_atom_site": "ed:atoms-in-the-cell",
            "expanded_atom_site_moment": "ed:moments-in-the-cell",
            "experiment_set": "ed:experiment-sets",
            "experiment_set_member": "ed:experiment-set-members",
            "experiment_type": "ed:experiment-type",
            "extinction": "ed:extinction",
            "extracted_intensity": "ed:extracted-intensities",
            "fit_parameter": "ed:fit-start-values",
            "fit_result": "ed:fit-converged",
            "fit_result_bank": "ed:fit-converged",
            "fit_result_phase": "ed:fit-converged",
            "fitting_mode": "ed:fitting-mode",
            "geom": "ed:bonds",
            "geom_bond": "ed:bonds",
            "geom_bond_rule": "ed:bond-rules",
            "instrument": "ed:instrument",
            "instrument_correction": "ed:instrument",
            "instrument_file": "ed:settings-file",
            "instrument_file_item": "ed:parameters-in-this-fit",
            "instrument_profile_table": "ed:peak-width",
            "irrep": "ed:order-parameters",
            "iso_deltamoment": "ed:magnetic-moments",
            "iso_displacivemode": "ed:displacive-modes",
            "iso_magneticmode": "ed:magnetic-modes",
            "iso_magneticmodematrix": "ed:coefficient-matrix",
            "iso_magneticmodenorm": "ed:mode-norms",
            "iso_moment": "ed:value-computed",
            "iso_occupancymode": "ed:occupancy",
            "iso_rotationalmode": "ed:rotational-modes",
            "iso_strainmode": "ed:lattice-strain",
            "joint_fit": "ed:joint-fit-weights",
            "linked_structure": "ed:structure",
            "magnetic_form_factor": "ed:magnetic-form-factors",
            "magnetic_reflections": "ed:magnetic",
            "metadata": "ed:project",
            "microstructure": "ed:crystal-size",
            "microstructure_shape": "ed:polyhedra",
            "microstructure_size_coefficient": "ed:domain-radius",
            "microstructure_strain_coefficient": "ed:lattice-strain",
            "minimizer": "ed:minimizer",
            "parametric_fit_shared": "ed:link-or-open-a-url",
            "parametric_fit_start": "ed:fit-start-values",
            "parent_propagation_vector": "ed:propagation-vectors",
            "parent_space_group": "ed:space-group",
            "pattern_chart": "ed:pattern",
            "pd_calc": "ed:structure-contributions",
            "pd_calc_overall": "ed:structure-contributions",
            "peak_correction": "ed:peak-correction",
            "peak_profile": "ed:peak-profile",
            "instrument_profile": "ed:peak-profile",
            "preferred_orientation": "ed:preferred-orientations",
            "project_experiment": "ed:experiment",
            "refine_ls": "ed:fitted-reflections",
            "refln": "ed:parameters-in-this-fit",
            "reflns": "ed:observed-reflections",
            "report": "ed:report",
            "report_file": "ed:report",
            "scattering_length": "ed:scattering-lengths",
            "scattering_source": "ed:scattering-source",
            "sequential_fit": "ed:sequential-fit",
            "sequential_fit_experiment": "ed:sequential-fit",
            "sequential_fit_extract": "ed:observed-reflections",
            "space_group": "ed:space-group",
            "space_group_magn": "ed:magnetic-form-factors",
            "space_group_magn_symbols": "ed:magnetic-group-symbols",
            "space_group_magn_transforms": "ed:horizontal-resize",
            "space_group_symop": "ed:horizontal-resize",
            "space_group_symop_magn_centering": "ed:magnetic-centring-vectors",
            "space_group_symop_magn_operation": "ed:horizontal-resize",
            "special_reflection": "ed:thin-reflection-lines",
            "structure_view": "ed:appearance",
            "su_format": "ed:uncertainty",
            "surface_roughness": "ed:surface-roughness"
        })

    function categoryIcon(category: string, fallback: string): string {
        const source = category === "@atoms" ? "atom_site" : category === "@displacement" ? "atom_site_aniso" : category;
        return categoryIcons[source] ?? fallback;
    }

    readonly property var fieldIcons: ({
            "absorption.abscor1": "ed:absorption-parameter",
            "absorption.mu_r": "ed:absorption-parameter",
            "atom_site_moment.crystalaxis_x": "ed:magnetic-moments",
            "atom_site_moment.crystalaxis_y": "ed:magnetic-moments",
            "atom_site_moment.crystalaxis_z": "ed:magnetic-moments",
            "background.coef": "ed:extracted-intensities",
            "background.intensity": "ed:background-intensity",
            "background.order": "ed:sequential-fit",
            "background.origin": "ed:origin",
            "background.position": "ed:position",
            "background.x_max": "ed:x-max",
            "background.x_min": "ed:x-min",
            "extinction.coefficient": "ed:extinction",
            "extinction.coefficient_11": "ed:coefficient-matrix",
            "extinction.coefficient_12": "ed:coefficient-x12",
            "extinction.coefficient_13": "ed:coefficient-x13",
            "extinction.coefficient_22": "ed:coefficient-x22",
            "extinction.coefficient_23": "ed:coefficient-x23",
            "extinction.coefficient_33": "ed:coefficient-x33",
            "extinction.crystal_radius": "ed:crystal-radius",
            "extinction.domain_radius": "ed:domain-radius",
            "extinction.mosaic_spread": "ed:mosaic-spread",
            "linked_structure.scale": "ed:joint-fit-weights",
            "magnetic_form_factor.j2_coefficient": "ed:magnetic-form-factors",
            "magnetic_form_factor.j4_coefficient": "ed:magnetic-form-factors",
            "magnetic_form_factor.j6_coefficient": "ed:magnetic-form-factors",
            "preferred_orientation.index_h": "ed:bank-angle",
            "preferred_orientation.index_k": "ed:bank-angle",
            "preferred_orientation.index_l": "ed:bank-angle",
            "preferred_orientation.march_r": "ed:aligned-orientations",
            "preferred_orientation.march_random_fract": "ed:random-orientations"
        })

    // Match specific fields before the prefixes shared across groups.
    function parameterIcon(name: string, category: string): string {
        return fieldIcons[category + "." + name] ?? ApplicationInfo.nameParameterIcon(name);
    }

    // A parameter's full name, qualified by its datablock and, in a loop, its row: d20.instrument_profile.broad_gauss_v,
    // lbco.atom_site.La.fract_x (the owner, 2026-11-14).
    function fullName(item): string {
        if (!item)
            return "";
        return item.fullName;
    }

    // A ParameterItem's name as IconLine pieces (§10).
    function isModeAmplitude(item): bool {
        return !!item && item.category.startsWith("iso_") && item.category.endsWith("mode");
    }

    function boundText(item, value: real): string {
        return isModeAmplitude(item) && !isFinite(value) ? "" : ApplicationInfo.parameterBound(value);
    }

    function segments(item) {
        // B iso and U iso draw their index below the line (FactorText).
        const pieces = item && item.name === "adp_iso" ? ApplicationInfo.nameSegments(item).map(piece => piece.text ? Object.assign({}, piece, {
                "factors": true
            }) : piece) : ApplicationInfo.nameSegments(item);
        if (!isModeAmplitude(item))
            return pieces;
        return pieces.map(piece => piece.elides ? Object.assign({}, piece, {
                color: EaStyle.Colors.sideBarButtonForeground
            }) : piece);
    }

    // The same pieces for a column's width alone (DataTable.columnTexts), handed out again from `lines`, the table's own
    // map, by all that a width hangs on: an edit, a filter or a new width of the sidebar makes none of 1000 again. Names
    // that differ in their row's label alone take one line's other pieces.
    function widthLine(item, lines) {
        const kind = [EaStyle.Sizes.fontPixelSize, item.blockKind, item.category, item.phaseIndex, item.name, item.tableName, item.rowLabel === ""].join("|");
        const key = `${kind}|${item.rowLabel}`;
        if (!lines.has(kind))
            lines.set(kind, names.segments(item));
        if (!lines.has(key))
            lines.set(key, lines.get(kind).map(piece => piece.elides ? Object.assign({}, piece, {
                    "text": item.rowLabel
                }) : piece));
        return lines.get(key);
    }

    // A picker's line: the name's pieces, a dot and the full name in the greyed text, which alone may be cut. The pieces
    // keep their width: a row label that gave way instead left the full name to run past the line's end.
    function withFullName(pieces, full: string): list<var> {
        const minor = String(EaStyle.Colors.themeForegroundMinor);
        return pieces.map(piece => Object.assign({}, piece, {
                "elides": false
            })).concat([
            {
                "text": "·",
                "color": minor
            },
            {
                "text": full,
                "color": minor,
                "elides": true
            }
        ]);
    }
    // A name no item stands for (a column of a fit's results the parameter list does not hold), drawn in the same form:
    // the block's icon (a structure's for a structure's category, else an experiment's), the category's, the last part as
    // the short name, then the full name (the owner, 2026-11-24). A name without a datablock (a fit's χ² and factors, a
    // column every bank has) has its category's icon alone.
    readonly property var structureCategories: ["cell", "space_group", "atom_site", "atom_sites", "atom_site_aniso", "atom_site_moment", "iso_displacivemode", "iso_occupancymode", "iso_strainmode", "scattering_length", "geom"]
    function unlistedLine(text: string): list<var> {
        // A factor's label comes before its name ("R_Bragg, cosio (%) · fit_result.r_bragg.cosio").
        const at = text.indexOf(" · ");
        const full = at > 0 ? text.slice(at + 3) : text;
        const parts = full.split(".");
        if (parts.length < 2)
            return [
                {
                    "text": text,
                    "elides": true,
                    "factors": true
                }
            ];
        const inBlock = parts.length > 2 && parts[0] !== "fit_result" && Session.categoryIcon(parts[1]) !== "";
        const line = [];
        if (inBlock) {
            const kind = names.structureCategories.indexOf(parts[1]) >= 0 ? "structure" : "experiment";
            line.push({
                "icon": names.blockIcon(kind),
                "color": String(AppColors.block(kind, 0))
            });
        }
        const category = parts[inBlock ? 1 : 0];
        const icon = names.categoryIcon(category, Session.categoryIcon(category));
        if (icon !== "")
            line.push({
                "icon": icon,
                "color": String(EaStyle.Colors.themeForegroundMinor)
            });
        line.push({
            "text": at > 0 ? text.slice(0, at) : names.unlistedName(parts, inBlock ? 1 : 0),
            "factors": true
        });
        return names.withFullName(line, full);
    }
    // A name's item in words, from the label registry (`category.item`: "|M|", "Weight fraction"), after its row where
    // the name has one (`category.row.item`: "Co1 |M|"); the raw item only for a name the registry lacks.
    function unlistedName(parts: list<string>, category: int): string {
        const item = parts[parts.length - 1];
        const forms = Session.labelForms(`${parts[category]}.${item}`);
        if (!forms.longText)
            return item;
        return parts.length - category === 3 ? `${parts[category + 1]} ${forms.longText}` : forms.longText;
    }
    // A value crysta derives from the fit (a moment's |M|, a weight fraction), by `sibling`, a parameter of the same row:
    // its block, category and row, then the value's own symbol, as its table's header has it.
    function derivedLine(sibling, full: string): list<var> {
        const parts = full.split(".");
        const name = parts[parts.length - 1];
        // The sibling's own name ends its line: its icon, when it has one, and its short name.
        const line = names.segments(sibling).slice(0, names.parameterIcon(sibling.name, sibling.category) !== "" ? -2 : -1);
        return names.withFullName(line.concat([
            {
                "text": Session.labelForms(`${parts[parts.length - 3]}.${name}`).longText || name
            }
        ]), full);
    }
    // A parameter in a picker (Evolution's selector, an alias's parameter): the parameter table's own coloured name, a
    // dot and the full name in the greyed text, which alone may be cut (the owner, 2026-11-17). Without an item, a
    // derived value by its `sibling`, else `fallback` alone.
    function pickerLine(item, fallback: string, sibling = null): list<var> {
        if (item)
            return names.withFullName(names.segments(item), names.fullName(item));
        if (sibling)
            return names.derivedLine(sibling, fallback.slice(fallback.indexOf(" · ") + 3));
        return names.unlistedLine(fallback);
    }
    // What a picker's search reads for a parameter: its short name and its full name, so either finds it.
    function pickerText(item, fallback: string): string {
        if (!item)
            return fallback;
        const row = item.rowLabel !== "" ? item.rowLabel + " " : "";
        return `${row}${item.tableName} · ${item.fullName}`;
    }
}
