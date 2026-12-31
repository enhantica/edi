// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_PROJECT_IMPORT_HPP
#define EDI_PROJECT_IMPORT_HPP

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "edi/io.hpp"

namespace edi {

// Importing another program's project (ADR-0098). An importer recognises its files by suffix and converts one into a
// new, unsaved project. The shared steps around every conversion name the project after its file, record where it
// came from, and refuse a parameter left without its metadata, so a further program only supplies the conversion.
struct ProjectImporter {
    std::string program;                // as users see it: "FullProf"
    std::vector<std::string> suffixes;  // lower case, with the dot: ".pcr", ".gsas.json"
    std::function<Project(const std::string& path, const WarningSink& on_warning)> convert;
    bool reads_neighbours = false;  // its file names others beside it, which the browser must be given too
};

// The importers in the order the Load project menu lists them.
std::vector<ProjectImporter> project_importers();
// Adds an importer after the built-in ones. A suffix another importer already claims is refused.
void register_project_importer(ProjectImporter importer);
// The importer whose suffix ends the file name, compared without case.
std::optional<ProjectImporter> project_importer_for(const std::string& path);
// The one of `paths` that `program`'s importer reads, the others being the files beside it. Throws IoError when none or
// more than one is.
std::string imported_project_among(const std::string& program, const std::vector<std::string>& paths);
// A file (not a folder) that one of the importers reads.
bool is_imported_project_path(const std::string& path);
// Converts the file with its importer and applies the shared steps. Throws IoError when no importer reads it.
Project import_project(const std::string& path, const WarningSink& on_warning = {});

// Exporting a copy of a project for another program (ADR-0098): the program's name, the file kinds its exports can
// hold, which the Save project as menu shows, and a writer that creates `directory` and returns the main file it wrote
// there. With `fixed`, nothing is free in the written file.
struct ProjectExporter {
    std::string program;             // as users see it: "FullProf"
    std::vector<std::string> files;  // {".pcr", ".dat"}; an export holding another kind is refused
    std::function<std::string(const Project& project, const std::string& directory, bool fixed)> write;
};

// The exporters in the order the Save project as menu lists them.
std::vector<ProjectExporter> project_exporters();
// Writes a copy of the project with the named program's exporter into the new `directory`; the name is matched without
// regard to case. Throws IoError when no exporter has that name, and whatever the writer refuses.
std::string export_project(const std::string& program, const Project& project, const std::string& directory,
                           bool fixed = false);

// Saves an imported project to `directory`, opens it again and compares every parameter's value (to the six
// significant digits a value without an s.u. is saved with), free flag and metadata. Throws IoError naming the
// first difference. Checks and the corpus tools use it; opening never does.
void check_import_roundtrip(const Project& imported, const std::string& directory);

namespace detail {
// A source name made usable as a project or datablock name: other characters become `_`, a name that cannot start
// one gets `fallback` in front, and it is cut to 31 characters.
std::string imported_name(std::string name, std::string_view fallback);
// The steps every importer's result goes through (also run by import_project).
void finish_imported_project(Project& project, const ProjectImporter& importer, const std::string& path);
// A file a project names, beside the project file: the name as written, else the one file whose name matches it
// without case. Empty when there is none; `on_several` is called when two match, and must not return.
std::filesystem::path sibling_file(const std::filesystem::path& project, const std::filesystem::path& name,
                                   const std::function<void()>& on_several);
// Parameters whose shifts the source program refines together, each by its own factor (a FullProf codeword group, a
// GSAS LNCN constraint): every member but the first becomes an alias tied to the first by
// `value = start + direction / first direction × (first − first start)`, and leaves the fit. Each group's aliases are
// named `<id>_<n>`. `refuse` gets the path of a member that has no name and must not return.
struct SharedShiftMember {
    Parameter* parameter = nullptr;
    double direction = 0.;
    std::string path;  // for a refusal
};
struct SharedShiftGroup {
    std::string id;
    std::vector<SharedShiftMember> members;
};
void add_shared_shift_relations(Project& project, const std::vector<SharedShiftGroup>& groups,
                                const std::function<void(const std::string& path)>& refuse);
// The same relation for one parameter that moves with several others:
// `value = start + Σ factor × (leader − leader start)`, written in its shortest form (`b`, `2 * b`, `b + 0.5`) where that
// gives the start within one unit in its last place. The parameter leaves the fit. Each `id` names the alias of a
// parameter that has none yet.
struct FollowedShift {
    Parameter* leader = nullptr;
    double factor = 0.;
    std::string id;
    std::string path;  // for a refusal
};
void add_followed_shifts(Project& project, Parameter* parameter, const std::string& id, const std::string& path,
                         const std::vector<FollowedShift>& shifts,
                         const std::function<void(const std::string& path)>& refuse);
// The volume of a structure's cell in Å³, from its lengths and angles.
double cell_volume(const Structure& structure);
// Phase scales the source program converts with the cell volume, as scale × w / Vᵖ: MAUD's incident intensity over V²,
// GSAS's histogram scale over V. With `shared`, one refined source factor moves every member, so each member but the
// first follows it as `first × c × (V_first / V)ᵖ`; otherwise each fixed member whose cell moves, and that follows no
// other relation, follows its own cell as `c / Vᵖ`. c keeps each starting value, the members leave the fit, and the aliases are named `<id>_<n>`.
// `refuse` gets the path of a member that has no name and must not return.
struct VolumeScaleMember {
    Parameter* scale = nullptr;
    std::string structure;  // the structure whose cell divides it
    std::string path;       // for a refusal
};
void add_volume_scale_relations(Project& project, const std::string& id, const std::vector<VolumeScaleMember>& members,
                                int power, bool shared, const std::function<void(const std::string& path)>& refuse);
// A compact or spaced Hermann-Mauguin symbol, with `:1`, `:2`, `:H` or `:R` naming the setting where the group has
// two; a bare symbol is the first setting of the International Tables, as MAUD's and TOPAS's tables list it.
// Nothing when the symbol or its setting is unknown.
std::optional<SpaceGroupSettingName> space_group_with_setting(const std::string& symbol);
// A new constant-wavelength powder experiment to fill from another program's file: no linked structure yet, and a 2θ
// offset of 0 that the instrument step can replace (it only changes an offset the experiment holds).
BraggPdExperiment imported_cw_powder_experiment(RadiationProbeEnum probe);
// Excludes the points of the ascending grid `x` that the source program does not fit, each run of them as one region
// whose bounds lie halfway to the fitted neighbours, so the grid is kept and every point gets the source's choice.
// False when no point is fitted.
bool exclude_unfitted(BraggPdExperiment& experiment, const std::vector<double>& x, const std::vector<bool>& fitted);
// A number as the relations write it: the fewest digits that read back as the same double.
std::string relation_number(double value);
// A file name another program wrote with its folder, as on the machine that wrote it (`c:\gsas\fap.xra`): the name
// alone, which is looked for beside the project.
std::string referenced_basename(const std::string& reference);
}  // namespace detail

}  // namespace edi

#endif
