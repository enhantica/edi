// SPDX-License-Identifier: BSD-3-Clause
#include "gpx_project.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>

#include "gpx_records.hpp"
#include "gsas_export.hpp"
#include "joined_text.hpp"

namespace edi::gpx {
namespace {
using json::Array;
using json::Object;
constexpr std::array cwl_names{"Zero", "U", "V", "W", "X", "Y", "SH/L"};
constexpr std::array tof_names{"Zero",   "difC",  "difA",  "2-theta", "alpha", "beta-0",
                               "beta-1", "sig-0", "sig-1", "sig-2",   "X",     "Y"};

Id entry(const Records& record, const Sequence& items, std::string_view label) {
    std::optional<Id> result;
    for (const auto item : items) {
        const auto& pair = record.sequence(item);
        require(pair.size() == 2, "invalid GPX tree entry");
        if (record.text(pair[0]) != label) continue;
        require(!result, "duplicate GPX tree entry " + std::string(label));
        result = pair[1];
    }
    if (!result) refuse("missing GPX tree entry " + std::string(label));
    return *result;
}

bool active(const Records& record, Id id, std::string_view key) {
    const auto value = record.find(id, key);
    return value && record.truth(*value);
}

bool any(const Records& record, const Sequence& values) {
    return std::any_of(values.begin(), values.end(),
                       [&](Id index) { return record.truth(index); });
}

bool restraints_active(const Records& record, Id input) {
    const auto& phases = record.dictionary(input).pairs;
    for (std::size_t i = 1; i < phases.size(); i += 2) {
        const auto& categories = record.dictionary(phases[i]).pairs;
        for (std::size_t j = 1; j < categories.size(); j += 2) {
            const auto category = categories[j];
            if (record.find(category, "Use") && !active(record, category, "Use")) continue;
            const auto& values = record.dictionary(category).pairs;
            for (std::size_t k = 0; k < values.size(); k += 2) {
                const auto& key = record.text(values[k]);
                if (key != "Use" && key != "Range" && key != "wtFactor" && key != "Coeff" &&
                    record.truth(values[k + 1]))
                    return true;
            }
        }
    }
    return false;
}

Array numbers(const Records& record, Id value) {
    const auto& array = record.array(value);
    std::size_t count = 1;
    for (const auto axis : array.shape) count *= axis;
    require(count <= 512, "unexpected GPX symmetry array size");
    Array result;
    for (std::size_t i = 0; i < count; ++i) result.emplace_back(record.element(array, i));
    return result;
}

Array symmetry_operators(const Records& record, Id group, bool magnetic = false) {
    require(!active(record, group, "SGFixed") && !active(record, group, "SGGray"),
            "unsupported nonstandard GPX symmetry operations");
    const bool inversion = active(record, group, "SGInv");
    const auto centres = numbers(record, record.field(group, "SGCen"));
    const auto& operators = record.sequence(record.field(group, "SGOps"));
    require(!centres.empty() && centres.size() % 3 == 0 && centres.size() <= 12 &&
                !operators.empty() && operators.size() <= 192,
            "invalid GPX space-group operators");
    Array expanded;
    Array spins;
    if (magnetic) {
        const auto token = record.field(group, "SpnFlp");
        if (const auto* rows = std::get_if<Sequence>(&record.value(token))) {
            for (const auto item : *rows) spins.emplace_back(record.number(item));
        } else {
            spins = numbers(record, token);
        }
    }
    const std::size_t symmetry_count = operators.size() * (inversion ? 2 : 1);
    require(!magnetic || spins.size() == symmetry_count * centres.size() / 3,
            "unsupported magnetic anti-translation or spin layout");
    for (std::size_t index = 0; index < operators.size(); ++index) {
        const auto& op = record.sequence(operators[index]);
        require(op.size() == 2, "invalid GPX symmetry operator");
        const auto rotation = numbers(record, op[0]);
        const auto translation = numbers(record, op[1]);
        require(rotation.size() == 9 && translation.size() == 3,
                "invalid GPX symmetry operator dimensions");
        for (std::size_t centre = 0; centre < centres.size(); centre += 3) {
            for (const auto sign : {1., -1.}) {
                if (sign < 0 && !inversion) break;
                Array row;
                for (const auto& value : rotation)
                    row.emplace_back(sign * value.number("rotation"));
                for (std::size_t axis = 0; axis < 3; ++axis)
                    row.emplace_back(sign * translation[axis].number("translation") +
                                     centres[centre + axis].number("centering"));
                if (magnetic) {
                    const auto spin = spins
                                          .at(centre / 3 * symmetry_count + index +
                                              (sign == 1. ? 0 : operators.size()))
                                          .number("spin");
                    require(spin == -1 || spin == 1, "invalid magnetic spin");
                    row.emplace_back(spin);
                }
                expanded.emplace_back(std::move(row));
            }
        }
    }
    return expanded;
}

Object phase_model(const Records& record, Id phase, const std::string& name) {
    const auto general = record.field(phase, "General");
    const auto rb = record.find(phase, "RBModels");
    if (rb) {
        const auto& rows = record.dictionary(*rb).pairs;
        for (std::size_t i = 1; i < rows.size(); i += 2)
            require(!record.truth(rows[i]), "active GSAS-II rigid body");
    }
    require(record.text(record.field(general, "Type")) == "nuclear" &&
                !active(record, general, "Modulated") && !active(record, general, "doPawley") &&
                !active(record, general, "HydIds") &&
                !active(record, record.field(general, "SH Texture"), "Order"),
            "unsupported phase type, texture, modulation, rigid bodies or Pawley intensities");
    const auto group = record.field(general, "SGData");
    const auto& isotopes = record.dictionary(record.field(general, "Isotope")).pairs;
    for (std::size_t i = 1; i < isotopes.size(); i += 2) {
        require(record.text(isotopes[i]) == "Nat. Abund.", "expected natural isotope abundance");
    }
    const auto& cell = record.sequence(record.field(general, "Cell"));
    require(cell.size() == 8, "expected GPX cell values");
    Array dimensions;
    for (std::size_t i = 1; i < 7; ++i) dimensions.emplace_back(record.number(cell[i]));

    const auto& pointers = record.sequence(record.field(general, "AtomPtrs"));
    require(pointers.size() == 4 && record.number(pointers[0]) == 3 &&
                record.number(pointers[1]) == 1 && record.number(pointers[3]) == 9,
            "unsupported GPX atom record layout");
    Array atoms;
    Array flags;
    Array codes;  // each site's stored symmetry code, which GSAS-II's fit reads (GSASIIstrIO.GetPhaseData)
    const auto code_at = static_cast<std::size_t>(record.number(pointers[2]));
    for (const auto id : record.sequence(record.field(phase, "Atoms"))) {
        const auto& row = record.sequence(id);
        require(row.size() >= 11, "incomplete GPX atom site");
        // GSAS-II stores text as a string or, in files from older releases, as bytes.
        const auto* stored = code_at < row.size() ? &record.value(row[code_at]) : nullptr;
        const auto* code = stored != nullptr ? std::get_if<std::string>(stored) : nullptr;
        const auto* bytes = stored != nullptr ? std::get_if<gpx::Bytes>(stored) : nullptr;
        codes.emplace_back(code != nullptr    ? json::Value(*code)
                           : bytes != nullptr ? json::Value(bytes->value)
                                              : json::Value());
        const auto& displacement = record.text(row[9]);
        require(displacement == "I" || (displacement == "A" && row.size() >= 17),
                "unsupported GPX atomic displacement");
        flags.emplace_back(record.text(row[2]));
        Array atom{record.text(row[0]),
                   record.text(row[1]),
                   record.number(row[3]),
                   record.number(row[4]),
                   record.number(row[5]),
                   record.number(row[6]),
                   displacement == "I" ? record.number(row[10]) : 0.};
        if (displacement == "A") {
            for (std::size_t i = 11; i < 17; ++i) atom.emplace_back(record.number(row[i]));
        }
        atoms.emplace_back(std::move(atom));
    }
    return {{"name", name},
            {"space_group", record.text(record.field(group, "SpGrp"))},
            {"laue", record.text(record.field(group, "SGLaue"))},
            {"unique_axis", record.text(record.field(group, "SGUniq"))},
            {"operators", symmetry_operators(record, group)},
            {"cell_refine", record.truth(cell[0])},
            {"atom_flags", std::move(flags)},
            {"site_codes", std::move(codes)},
            {"cell", std::move(dimensions)},
            {"atoms", std::move(atoms)}};
}

Object magnetic_model(const Records& record, Id phase, const Object& standard) {
    const auto nuclear = json::Value(standard);
    const auto general = record.field(phase, "General");
    require(!active(record, general, "Modulated") && !active(record, general, "doPawley") &&
                !active(record, record.field(general, "SH Texture"), "Order"),
            "unsupported magnetic modulation or texture");
    const auto group = record.field(general, "SGData");
    require(nuclear.at("space_group").string("nuclear space group") ==
                record.text(record.field(group, "SpGrp")),
            "magnetic cell setting differs");
    const auto& cell = record.sequence(record.field(general, "Cell"));
    require(cell.size() == 8, "missing magnetic cell");
    for (std::size_t i = 0; i < 6; ++i) {
        require(std::abs(record.number(cell[i + 1]) -
                         nuclear.at("cell").array("nuclear cell")[i].number("cell")) < 1e-8,
                "independent magnetic and nuclear cells are not representable in EasyDiffraction");
    }
    require(record.truth(cell[0]) == nuclear.at("cell_refine").boolean("cell refine flag"),
            "the magnetic and nuclear cells are refined differently");
    const auto& pointers = record.sequence(record.field(general, "AtomPtrs"));
    require(pointers.size() == 4 && record.number(pointers[0]) == 3 &&
                record.number(pointers[1]) == 1 && record.number(pointers[3]) == 12,
            "unsupported magnetic atom layout");
    Array moments, site_flags;
    for (const auto id : record.sequence(record.field(phase, "Atoms"))) {
        const auto& row = record.sequence(id);
        require(row.size() >= 14 && record.text(row[12]) == "I",
                "unsupported magnetic site displacement");
        const auto& name = record.text(row[0]);
        const auto& type = record.text(row[1]);
        const auto& sites = nuclear.at("atoms").array("nuclear atoms");
        const auto nucleus = std::find_if(sites.begin(), sites.end(), [&](const auto& candidate) {
            const auto& atom = candidate.array("nuclear atom");
            return atom[0].string("atom name") == name && atom[1].string("atom type") == type;
        });
        require(nucleus != sites.end(), "magnetic site has no matching nuclear site");
        const auto& atom = nucleus->array("nuclear site");
        require(atom.size() == 7, "magnetic site requires a matching isotropic nuclear site");
        for (std::size_t i = 0; i < 4; ++i) {
            require(
                std::abs(record.number(row[3 + i]) - atom[2 + i].number("atom location")) < 1e-8,
                "independent magnetic site coordinates are not representable");
        }
        require(std::abs(record.number(row[13]) - atom[6].number("isotropic displacement")) < 1e-8,
                "independent magnetic site displacement is not representable");
        // The site's position, occupancy and Uiso are the nuclear site's, which edi holds once. The copy moves
        // with them only when it refines the same of them and an equivalence ties each to the nuclear value; the
        // import checks the equivalences once the nuclear site's free values are known.
        const auto& flags = record.text(row[2]);
        const auto& nuclear_flags = nuclear.at("atom_flags")
                                        .array("nuclear flags")[static_cast<std::size_t>(nucleus - sites.begin())]
                                        .string("nuclear flags");
        // At a site whose symmetry fixes every coordinate, as an inversion centre does, X varies nothing on either
        // side (GSASIIspc.GetCSxinel of its stored code), so the two may differ there.
        const auto& codes = nuclear.get("site_codes");
        const auto& code =
            codes.is_null() ? json::Value()
                            : codes.array("site codes").at(static_cast<std::size_t>(nucleus - sites.begin()));
        const auto& vary = code.is_null() ? json::Value()
                                          : gsas_ii_tables().at("site_vary").get(code.string("site symmetry code"));
        const bool coordinates_fixed =
            !vary.is_null() && std::ranges::all_of(vary.array("site vary").at(0).array("site vary ids"),
                                                   [](const json::Value& varied) { return varied.number("id") == 0; });
        for (const char letter : {'X', 'F', 'U'}) {
            if (letter == 'X' && coordinates_fixed) continue;
            const bool copy = flags.find(letter) != std::string::npos;
            const bool own = nuclear_flags.find(letter) != std::string::npos;
            require(copy == own, "the magnetic site " + std::string(name) +
                                     " refines its position, occupancy or displacement apart from its nuclear site");
        }
        moments.emplace_back(Array{name, type, record.number(row[7]), record.number(row[8]),
                                   record.number(row[9]),
                                   Array(3, flags.find('M') != std::string::npos)});
        site_flags.emplace_back(Array{name, std::string(flags)});
    }
    const auto lande = record.find(general, "Lande g");
    if (lande) {
        for (const auto factor : record.sequence(*lande))
            require(std::abs(record.number(factor) - 2.) < 1e-8, "unsupported magnetic g factor");
    }
    // GSAS-II's MagDmin: the d below which magnetic reflections stop, 0 for none.
    json::Value d_min;
    if (const auto limit = record.find(general, "MagDmin")) d_min = record.number(*limit);
    return {{"operations", symmetry_operators(record, group, true)},
            {"moments", std::move(moments)},
            {"group", record.text(record.field(group, "MagSpGrp"))},
            {"d_min", d_min},
            {"site_flags", std::move(site_flags)}};
}

Array parameter(const Records& record, Id dictionary, const char* key,
                std::size_t value_index = 0) {
    const auto field = record.field(dictionary, key);
    if (const auto* data = std::get_if<gpx::Array>(&record.value(field))) {
        require(data->shape.size() == 1 && data->shape.front() >= value_index + 2,
                std::string("invalid GPX parameter ") + key);
        return {record.element(*data, value_index), record.element(*data, value_index + 1) != 0};
    }
    const auto& values = record.sequence(field);
    require(values.size() >= value_index + 2, std::string("invalid GPX parameter ") + key);
    return {record.number(values[value_index]), record.truth(values[value_index + 1])};
}

void fixed(const Records& record, Id dictionary, const char* key, double neutral = 0.,
           std::size_t index = 0) {
    const auto pair = parameter(record, dictionary, key, index);
    require(pair[0].number(key) == neutral && !pair[1].boolean(key),
            std::string("unsupported active GPX parameter ") + key);
}

// A size or mustrain model as GSAS-II stores it: the model name, [value, axial value, mx] with
// their flags, the uniaxial axis, and the ellipsoid or generalized terms with their flags. GSAS-II keeps the other
// models' fields when the model changes and reads only the selected model's (GSASIIstrIO.GetHistogramPhaseData), so
// the others are returned neutral: nothing that reads or compares the model can see them.
Object broadening(const Records& record, Id link, const char* key) {
    const auto& spec = record.sequence(record.field(link, key));
    require(spec.size() >= 6, std::string("invalid GPX ") + key);
    const auto numbers = [&](Id id) {
        Array out;
        for (const Id item : record.sequence(id)) out.emplace_back(record.number(item));
        return out;
    };
    const auto flags = [&](Id id) {
        Array out;
        for (const Id item : record.sequence(id)) out.emplace_back(record.truth(item));
        return out;
    };
    auto values = numbers(spec[1]);
    auto refine = flags(spec[2]);
    require(values.size() == 3 && refine.size() == 3, std::string("invalid GPX ") + key);
    const std::string& model = record.text(spec[0]);
    auto axis = numbers(spec[3]);
    auto terms = numbers(spec[4]);
    auto terms_refine = flags(spec[5]);
    const bool isotropic = model == "isotropic", uniaxial = model == "uniaxial";
    if (!uniaxial) {
        values[1] = 0.;
        refine[1] = false;
        axis = Array{0., 0., 1.};
    }
    if (isotropic || uniaxial) {
        terms = Array{};
        terms_refine = Array{};
    } else {
        values[0] = 0.;
        refine[0] = false;
    }
    return {{"model", model},               {"values", std::move(values)},
            {"refine", std::move(refine)},  {"axis", std::move(axis)},
            {"terms", std::move(terms)},    {"terms_refine", std::move(terms_refine)}};
}

// A phase's settings in one pattern. GSAS-II reads no Babinet terms for a magnetic phase.
Object phase_link(const Records& record, Id link, bool magnetic = false) {
    require(!active(record, link, "LeBail"), "unsupported Le Bail intensities");
    if (const auto layer = record.find(link, "Layer Disp")) {
        if (!record.none(*layer)) fixed(record, link, "Layer Disp");
    }
    if (record.find(link, "Extinction")) fixed(record, link, "Extinction");
    if (!magnetic) {
        const auto babinet = record.field(link, "Babinet");
        fixed(record, babinet, "BabA");
        fixed(record, babinet, "BabU");
    }
    const auto& orientation = record.sequence(record.field(link, "Pref.Ori."));
    require(orientation.size() >= 3 && record.text(orientation[0]) == "MD" &&
                record.number(orientation[1]) == 1. && !record.truth(orientation[2]),
            "preferred orientation must be neutral");
    const auto& strain = record.sequence(record.field(link, "HStrain"));
    require(strain.size() == 2 && !any(record, record.sequence(strain[0])) &&
                !any(record, record.sequence(strain[1])),
            "hydrostatic strain must be inactive");
    auto size = broadening(record, link, "Size");
    auto mustrain = broadening(record, link, "Mustrain");
    const auto first = [](const Object& model, const char* key) {
        for (const auto& [name, value] : model) {
            if (name == key) return value.array(key).front();
        }
        refuse(std::string("missing GPX ") + key);
    };
    return {{"size_um", first(size, "values")},
            {"size_refine", first(size, "refine")},
            {"microstrain_ppm", first(mustrain, "values")},
            {"strain_refine", first(mustrain, "refine")},
            {"size", std::move(size)},
            {"mustrain", std::move(mustrain)},
            {"phase_scale", parameter(record, link, "Scale")}};
}

Object sample_model(const Records& record, Id sample) {
    const auto& geometry = record.text(record.field(sample, "Type"));
    require(geometry == "Debye-Scherrer" || geometry == "Bragg-Brentano",
            "unsupported GPX sample geometry");
    // GSAS-II reads Absorption and the displacements for Debye-Scherrer, the shift, transparency and roughness for
    // Bragg-Brentano (GSASIIstrIO.GetSampleParms); the other geometry's are kept but unused.
    const bool debye = geometry == "Debye-Scherrer";
    const auto keys = debye ? std::vector<const char*>{"Absorption"}
                            : std::vector<const char*>{"Shift", "Transparency", "SurfRoughA", "SurfRoughB"};
    for (const auto key : keys) {
        if (record.find(sample, key)) fixed(record, sample, key);
    }
    const auto displacement = [&](const char* key) {
        return debye ? parameter(record, sample, key) : Array{0., false};
    };
    return {{"scale", parameter(record, sample, "Scale")},
            {"radius_mm", record.number(record.field(sample, "Gonio. radius"))},
            {"displace_x", displacement("DisplaceX")},
            {"displace_y", displacement("DisplaceY")},
            {"geometry", geometry}};
}

Object instrument_model(const Records& record, Id input, std::string& mode) {
    const auto& parts = record.sequence(input);
    require(parts.size() == 2 && record.dictionary(parts[1]).pairs.empty(),
            "unsupported auxiliary instrument settings");
    const auto instrument = parts[0];
    const auto& type = record.sequence(record.field(instrument, "Type"));
    require(type.size() >= 2, "missing GPX instrument mode");
    mode = record.text(type[1]);
    require(mode == "PNC" || mode == "PXC" || mode == "PNT",
            "unsupported GPX instrument type " + mode);
    const auto& settings = record.dictionary(instrument).pairs;
    Object output;
    const auto approved = [&](const std::string& name) {
        return name == "Type" || name == "Source" || name == "Bank" || name == "Azimuth" ||
               name == "Polariz." || name == "Z";
    };
    for (std::size_t i = 0; i < settings.size(); i += 2) {
        const auto& name = record.text(settings[i]);
        if (mode == "PNT") {
            if (std::find(tof_names.begin(), tof_names.end(), name) != tof_names.end()) continue;
            if (name == "fltPath" || approved(name)) continue;
            require(name == "difB" || name == "sig-q" || name == "beta-q",
                    "unsupported TOF instrument parameter " + name);
        } else {
            if (std::find(cwl_names.begin(), cwl_names.end(), name) != cwl_names.end()) continue;
            require(approved(name) || name == "Lam" || name == "Lam1" || name == "Lam2" ||
                        name == "I(L2)/I(L1)",
                    "unsupported CW instrument parameter " + name);
        }
    }
    if (mode == "PNT") {
        for (const auto key : {"difB", "sig-q", "beta-q"}) {
            if (record.find(instrument, key)) fixed(record, instrument, key, 0., 1);
        }
        for (const auto key : tof_names) {
            if (key == std::string_view("difA") && !record.find(instrument, key)) {
                output.emplace_back(key, Array{0., false});
            } else {
                output.emplace_back(key, parameter(record, instrument, key, 1));
            }
        }
        output.emplace_back("Z", record.find(instrument, "Z")
                                     ? parameter(record, instrument, "Z", 1)
                                     : Array{0., false});
    } else {
        if (record.find(instrument, "Z")) {
            auto z = parameter(record, instrument, "Z", 1);
            if (z[0].number("Z") != 0. || z[1].boolean("Z")) {
                output.emplace_back("Z", std::move(z));
            }
        }
        for (const auto key : cwl_names)
            output.emplace_back(key, parameter(record, instrument, key, 1));
        const bool doublet = record.find(instrument, "Lam2").has_value();
        output.emplace_back("Lam", parameter(record, instrument, doublet ? "Lam1" : "Lam", 1));
        if (doublet) {
            require(mode == "PXC", "unsupported neutron wavelength doublet");
            output.emplace_back("Lam2", parameter(record, instrument, "Lam2", 1));
            output.emplace_back("ratio", parameter(record, instrument, "I(L2)/I(L1)", 1));
        }
        if (mode == "PXC") {
            output.emplace_back("polarization", parameter(record, instrument, "Polariz.", 1));
            output.emplace_back("azimuth", parameter(record, instrument, "Azimuth", 1));
        }
    }
    return output;
}

Object background_model(const Records& record, Id input) {
    const auto& background = record.sequence(input);
    require(background.size() == 2, "unexpected GPX background layout");
    const auto& terms = record.sequence(background[0]);
    const auto extra = background[1];
    const auto& kind = record.text(terms.at(0));
    require(terms.size() > 3 && (kind == "chebyschev" || kind == "chebyschev-1") &&
                record.number(terms[2]) == static_cast<double>(terms.size() - 3),
            "expected GSAS-II's chebyschev-1 background");
    for (const auto key : {"nDebye", "nPeaks", "debyeTerms", "peaksList"}) {
        require(!active(record, extra, key),
                std::string("unsupported additional background: ") + key);
    }
    // A fixed background pattern: another histogram, added times a multiplier and not refined.
    json::Value pattern, multiplier;
    const auto link = record.find(extra, "background PWDR");
    const bool linked = link && !record.sequence(*link).empty() && record.truth(record.sequence(*link)[0]);
    // fixback is GSAS-II's copy of that pattern on these points, kept once it has calculated; without a pattern
    // it would be a background of its own.
    require(linked || !active(record, extra, "fixback"), "unsupported additional background: fixback");
    if (link) {
        const auto& values = record.sequence(*link);
        require(!values.empty(), "unsupported linked powder background");
        if (record.truth(values[0])) {
            require(values.size() == 3 && !record.truth(values[2]),
                    "a refined background pattern is not read");
            pattern = std::string(record.text(values[0]));
            multiplier = record.number(values[1]);
        }
    }
    Array coefficients;
    for (std::size_t i = 3; i < terms.size(); ++i)
        coefficients.emplace_back(record.number(terms[i]));
    Object out{{"refine", record.truth(terms[1])},
               {"coefficients", std::move(coefficients)},
               {"basis", kind}};
    if (!pattern.is_null()) {
        out.emplace_back("pattern", std::move(pattern));
        out.emplace_back("pattern_multiplier", std::move(multiplier));
    }
    return out;
}

Array observations(const Records& record, Id input) {
    const auto& data = record.sequence(input);
    require(data.size() >= 2 && !active(record, data[0], "Dummy") &&
                record.number(record.field(data[0], "wtFactor")) == 1.,
            "expected measured observations and unit histogram weight");
    Array output;
    if (const auto* table = std::get_if<gpx::Array>(&record.value(data[1]))) {
        require(table->shape.size() == 2 && table->shape[0] >= 3 && table->shape[1] >= 2 &&
                    table->shape[1] <= 200'000,
                "inconsistent GPX masked observation table");
        const auto count = table->shape[1];
        output.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            Array observed{record.element(*table, i), record.element(*table, count + i),
                           record.element(*table, 2 * count + i)};
            if (record.masked(*table, i) || record.masked(*table, count + i) ||
                record.masked(*table, 2 * count + i))
                observed.emplace_back(true);
            output.emplace_back(std::move(observed));
        }
    } else {
        const auto& columns = record.sequence(data[1]);
        require(columns.size() >= 3, "missing GPX observation columns");
        const auto& x = record.array(columns[0]);
        const auto& y = record.array(columns[1]);
        const auto& w = record.array(columns[2]);
        require(x.shape.size() == 1 && x.shape.front() >= 2 && x.shape.front() <= 200'000 &&
                    y.shape == x.shape && w.shape == x.shape,
                "inconsistent GPX observation columns");
        output.reserve(x.shape.front());
        for (std::size_t i = 0; i < x.shape.front(); ++i) {
            Array observed{record.element(x, i), record.element(y, i), record.element(w, i)};
            if (record.masked(x, i) || record.masked(y, i) || record.masked(w, i))
                observed.emplace_back(true);
            output.emplace_back(std::move(observed));
        }
    }
    return output;
}
// GSAS-II's equivalences as edi relations. Each variable is resolved to a phase (by index, or the paired magnetic
// phase), a histogram (by index) and a site label. A paired magnetic phase repeats its nuclear phase's sites, scale
// and widths, so its copies of them are read as the nuclear values: a row that then names one value only is the
// pairing itself. Equal isotropic displacements in the Phase group stay ADP ties, as before; every other row is a
// relation the import resolves (`relations`), and a moment hold clears the moment's flag.
// Whether `phase` takes part in the pattern `name`: GSAS-II reads none of an unused link's values
// (GSASIIstrIO.GetHistogramPhaseData), so every check and conversion reads only links this admits.
bool in_use(const Records& record, Id phase, const std::string& name) {
    const auto link = record.find(record.field(phase, "Histograms"), name);
    return link && (!record.find(*link, "Use") || active(record, *link, "Use"));
}

// GSAS-II's own refine flag of the entry `key` of `holder`: the entry at `index` of its [value, ..., flag] row, or
// none when the entry is missing or has no flag there.
std::optional<bool> raw_flag(const Records& record, std::optional<Id> holder, const std::string& key,
                             std::size_t index) {
    if (!holder) return std::nullopt;
    const auto item = record.find(*holder, key);
    if (!item) return std::nullopt;
    const auto* row = std::get_if<Sequence>(&record.value(*item));
    if (row == nullptr || row->size() <= index) return std::nullopt;
    const auto& flag = record.value((*row)[index]);
    // A flag GSAS-II wrote as a number (0 or 1) reads as one.
    if (!std::holds_alternative<bool>(flag) && !std::holds_alternative<std::int64_t>(flag)) return std::nullopt;
    return record.truth((*row)[index]);
}

// Whether GSAS-II's fit has the value `name` of `phase` (0: none) in the pattern `pattern` whose sample geometry is
// `geometry`: a phase's value in a pattern only while the phase is used there and, for a size or strain term, the
// selected model has it (GSASIIstrIO.GetHistogramPhaseData); a pattern's sample value only for its own geometry
// (GSASIIstrIO.GetSampleParms). Everything else is kept in the file but not in the fit.
bool in_fit(const Records& record, Id phase, const std::string& pattern, const std::string& geometry,
            const std::map<std::string, bool>& instrument, const std::string& name) {
    if (phase == 0) {
        static const std::set<std::string> debye{"Absorption", "DisplaceX", "DisplaceY"};
        static const std::set<std::string> bragg{"Shift", "Transparency", "SurfRoughA", "SurfRoughB"};
        if (name == "Scale" || debye.contains(name) || bragg.contains(name)) {
            return geometry == "Debye-Scherrer" ? !bragg.contains(name) : !debye.contains(name);
        }
        // An instrument value is in the fit under its own name only: a profile loaded over the old one replaces the
        // instrument record and keeps the constraints, so a saved Lam names nothing once a doublet's Lam1 is there
        // (GSASIIstrIO.GetHistogramData).
        static const std::set<std::string> instrument_keys{
            "Lam",   "Lam1",  "Lam2",    "I(L2)/I(L1)", "Zero",   "Polariz.", "U",      "V",      "W",
            "X",     "Y",     "Z",       "SH/L",        "difC",   "difA",     "difB",   "alpha",  "alpha-0",
            "alpha-1", "beta-0", "beta-1", "beta-q",    "sig-0",  "sig-1",    "sig-2",  "sig-q",  "Azimuth"};
        return !instrument_keys.contains(name) || instrument.contains(name);
    }
    if (!in_use(record, phase, pattern)) return false;
    for (const char* kind : {"Size", "Mustrain"}) {
        const std::string prefix = std::string(kind) + ";";
        if (!name.starts_with(prefix)) continue;
        const auto link = record.field(record.field(phase, "Histograms"), pattern);
        const auto& model = record.text(record.sequence(record.field(link, kind)).at(0));
        const auto term = name.substr(prefix.size());
        const bool axial = model == "isotropic" || model == "uniaxial";
        if (term == "mx") return true;
        if (term == "i") return axial;
        if (term == "a") return model == "uniaxial";
        return !axial;
    }
    return true;
}

// A magnetic phase, the nuclear phase it pairs with, and its model, which the holds and pairings are added to.
struct MagneticPhase {
    Id id = 0;
    std::size_t nuclear = 0;
    Object* model = nullptr;
};

// One GSAS-II value a constraint names, as edi reads it: a magnetic copy names its nuclear value.
struct Term {
    double multiplier = 0.;
    Object variable;
    std::string key;
    std::string raw;  // the GSAS-II value itself: a magnetic copy apart from its nuclear value
    bool moment = false;
    // The magnetic phase of a copy or a moment, else none.
    const MagneticPhase* magnetic = nullptr;
    // Whether GSAS-II's fit has the value at all (in_fit, and the site's displacement model for a displacement).
    bool active = true;
    // GSAS-II's own refine flag where edi may drop the value (a fixed zero instrument term), else unknown.
    std::optional<bool> refined;
};

// An equivalence: every term as GSAS-II lists it, and its distinct edi values.
struct ConstraintRow {
    std::string scope;
    std::vector<Term> terms;
    std::vector<Term> distinct;
};

struct ReadConstraints {
    std::vector<ConstraintRow> rows;
    std::vector<Term> holds;
};

// A site's row in `phase` by its random id.
const Sequence& constraint_site(const Records& record, Id phase, std::int64_t identifier) {
    for (const auto atom : record.sequence(record.field(phase, "Atoms"))) {
        const auto& fields = record.sequence(atom);
        const auto* key = std::get_if<std::int64_t>(&record.value(fields.back()));
        if (key && *key == identifier) return fields;
    }
    refuse("unresolved GSAS-II constraint site");
}

// The label of the site `atom` a term names; `out` is out of the fit when the site has the other displacement model.
json::Value read_term_site(const Records& record, Id phase_record, std::int64_t atom, const std::string& name,
                           Term& out) {
    const auto& fields = constraint_site(record, phase_record, atom);
    json::Value label = std::string(record.text(fields[0]));
    // The Atoms grid switches a site between isotropic and anisotropic displacement and keeps the
    // other model's values; GSAS-II's fit has only the selected model's (GSASIIstrIO.GetPhaseData).
    const auto& model = record.text(fields.at(out.magnetic != nullptr ? 12 : 9));
    if (name == "AUiso") out.active = model == "I";
    if (name.size() == 4 && name.starts_with("AU")) out.active = model == "A";
    return label;
}

// Records that a magnetic copy refines as its nuclear value.
void record_pairing(const Term& copy) {
    // The model entry `key` of a magnetic phase's model.
    const auto model_entry = [](Object& model, const char* key) -> json::Value& {
        const auto found =
            std::find_if(model.begin(), model.end(), [&](const auto& item) { return item.first == key; });
        if (found != model.end()) return found->second;
        model.emplace_back(key, Array{});
        return model.back().second;
    };
    std::get<Array>(model_entry(*copy.magnetic->model, "paired").data)
        .emplace_back(Array{copy.variable[0].second, copy.variable[3].second, copy.variable[2].second});
}

// Whether GSAS-II's fit has the background coefficient `name` of the pattern whose background is `background`, and
// whether it varies it.
void read_background_flag(const Records& record, Id background, const std::string& name, Term& out) {
    // One flag for every background coefficient, the second entry of the background's term list. A
    // coefficient past the background's count, which a shortened background leaves its constraints
    // naming, is not in the fit (GSASIIstrIO.GetBackgroundParms).
    const auto& terms = record.sequence(record.sequence(background).at(0));
    const auto index = name.substr(5);
    const bool exists = !index.empty() && index.size() < 6 &&
                        std::ranges::all_of(index, [](char c) { return c >= '0' && c <= '9'; }) &&
                        std::stoul(index) + 3 < terms.size();
    out.active = out.active && exists;
    out.refined = exists && terms.size() > 1 && record.truth(terms[1]);
}

// GSAS-II's own refine flag of the value `name` in `link`, a phase's entry for one pattern.
std::optional<bool> link_flag(const Records& record, Id link, const std::string& name) {
    const bool babinet = name == "BabA" || name == "BabU";
    if (name == "MD") {
        // The March-Dollase ratio's flag, the third entry of the preferred orientation.
        const auto& orientation = record.sequence(record.field(link, "Pref.Ori."));
        return orientation.size() > 2 && record.truth(orientation[2]);
    }
    return raw_flag(record, babinet ? record.find(link, "Babinet") : std::optional<Id>(link), name, 1);
}

// Adds a term to an equivalence. The same value again is only read as the pairing of a magnetic copy with its
// nuclear value.
void add_equivalence_term(ConstraintRow& read, Term term) {
    read.terms.push_back(term);
    auto& distinct = read.distinct;
    const auto same = std::find_if(distinct.begin(), distinct.end(),
                                   [&](const Term& t) { return t.key == term.key; });
    if (same == distinct.end()) {
        distinct.push_back(std::move(term));
        return;
    }
    // The same value twice in one equivalence is no pairing: one term must be the magnetic copy and
    // the other its own nuclear value.
    require((term.magnetic == nullptr) != (same->magnetic == nullptr),
            "a GSAS-II equivalence names " + term.variable[0].second.string("name") + " twice");
    require(same->multiplier == term.multiplier,
            "a paired GSAS-II constraint scales a value against its own copy");
    // A magnetic copy in one equivalence with its nuclear value, at the same factor: the proof that
    // the two refine as one, which every value both phases refine needs.
    record_pairing(term.magnetic ? term : *same);
}

ReadConstraints read_constraints(const Records& record, Id input, const std::vector<Id>& phases,
                                 const std::vector<MagneticPhase>& magnetics, const std::vector<Id>& histograms,
                                 const std::vector<std::string>& histogram_names,
                                 const std::vector<std::string>& geometries,
                                 const std::vector<std::map<std::string, bool>>& instruments,
                                 const std::vector<Id>& samples, const std::vector<Id>& backgrounds) {
    const auto random_id = [&](Id object) {
        const auto* value = std::get_if<std::int64_t>(&record.value(record.field(object, "ranId")));
        require(value != nullptr, "invalid GSAS-II random identifier");
        return *value;
    };
    std::vector<std::int64_t> phase_ids, histogram_ids;
    phase_ids.reserve(phases.size());
    histogram_ids.reserve(histograms.size());
    for (const auto phase : phases) phase_ids.push_back(random_id(phase));
    for (const auto histogram : histograms) histogram_ids.push_back(random_id(histogram));
    std::vector<std::int64_t> magnetic_ids;
    magnetic_ids.reserve(magnetics.size());
    for (const auto& magnetic : magnetics) magnetic_ids.push_back(random_id(magnetic.id));
    const auto resolve = [&](Id term_id) {
        const auto& term = record.sequence(term_id);
        require(term.size() == 2, "invalid GSAS-II constraint term");
        const auto* variable = std::get_if<ObjectState>(&record.value(term[1]));
        if (!variable || variable->type != Factory::Variable || !variable->state) {
            refuse("invalid GSAS-II constraint variable");
        }
        const auto state = *variable->state;
        Term out;
        out.multiplier = record.number(term[0]);
        require(std::isfinite(out.multiplier) && out.multiplier != 0., "invalid GSAS-II constraint multiplier");
        const auto name = std::string(record.text(record.field(state, "name")));
        const auto* phase = std::get_if<std::int64_t>(&record.value(record.field(state, "phase")));
        const auto* histogram = std::get_if<std::int64_t>(&record.value(record.field(state, "histogram")));
        const auto* atom = std::get_if<std::int64_t>(&record.value(record.field(state, "atom")));
        require((phase || record.none(record.field(state, "phase"))) &&
                    (histogram || record.none(record.field(state, "histogram"))) &&
                    (atom || record.none(record.field(state, "atom"))),
                "invalid GSAS-II constraint identifiers");
        json::Value phase_index, histogram_index, label;
        out.moment = name == "AMx" || name == "AMy" || name == "AMz";
        Id phase_record = 0;
        if (phase) {
            const auto copy = std::find(magnetic_ids.begin(), magnetic_ids.end(), *phase);
            if (copy != magnetic_ids.end()) {
                out.magnetic = &magnetics[static_cast<std::size_t>(copy - magnetic_ids.begin())];
                phase_record = out.magnetic->id;
                // A copy of a nuclear value is that value; a moment is the magnetic site's own, marked by a negative
                // phase: -1 for the first nuclear phase's moments.
                const auto nuclear = static_cast<double>(out.magnetic->nuclear);
                phase_index = out.moment ? json::Value(-nuclear - 1) : json::Value(nuclear);
            } else {
                const auto found = std::find(phase_ids.begin(), phase_ids.end(), *phase);
                require(found != phase_ids.end(), "GSAS-II constraint names an unknown phase");
                phase_record = phases[static_cast<std::size_t>(found - phase_ids.begin())];
                phase_index = static_cast<double>(found - phase_ids.begin());
                require(!out.moment, "GSAS-II constraint names a moment of a nuclear phase");
            }
            if (atom) {
                label = read_term_site(record, phase_record, *atom, name, out);
            }
        } else {
            require(!atom, "GSAS-II constraint names a site without its phase");
        }
        if (histogram) {
            const auto found = std::find(histogram_ids.begin(), histogram_ids.end(), *histogram);
            require(found != histogram_ids.end(), "GSAS-II constraint names an unknown histogram");
            const auto h = static_cast<std::size_t>(found - histogram_ids.begin());
            histogram_index = static_cast<double>(h);
            out.active = in_fit(record, phase_record, histogram_names[h], geometries[h], instruments[h], name);
            // GSAS-II's own flag, for a value edi may leave out once it is fixed (a zero instrument, sample or
            // phase-link term): whether GSAS-II varies it does not depend on edi keeping it.
            if (phase_record == 0 && name.starts_with("Back;")) {
                read_background_flag(record, backgrounds[h], name, out);
            } else if (phase_record == 0 && name == "BF mult") {
                // The background pattern's multiplier, varied only with a pattern named and its own flag on.
                const auto linked = record.find(record.sequence(backgrounds[h]).at(1), "background PWDR");
                const auto& values = linked ? record.sequence(*linked) : std::vector<Id>{};
                out.refined = values.size() > 2 && record.truth(values[0]) && record.truth(values[2]);
            } else if (phase_record == 0) {
                out.refined = instruments[h].contains(name) ? std::optional(instruments[h].at(name))
                                                            : raw_flag(record, samples[h], name, 1);
            } else if (const auto link = record.find(record.field(phase_record, "Histograms"), histogram_names[h])) {
                out.refined = link_flag(record, *link, name);
            }
        }
        out.variable = Object{{"name", name}, {"phase", phase_index}, {"histogram", histogram_index},
                              {"atom", label}};
        out.key = json::write(out.variable);
        out.raw = out.key + (out.magnetic != nullptr && !out.moment ? " magnetic" : "");
        return out;
    };
    ReadConstraints out;
    const auto& groups = record.dictionary(input).pairs;
    for (std::size_t i = 0; i < groups.size(); i += 2) {
        const auto& scope = record.text(groups[i]);
        if (scope.starts_with('_') || !record.truth(groups[i + 1])) continue;
        require(scope == "Hist" || scope == "HAP" || scope == "Phase", "unsupported GSAS-II " +
                                                                           std::string(scope) + " constraints");
        for (const auto row : record.sequence(groups[i + 1])) {
            const auto& terms = record.sequence(row);
            require(!terms.empty(), "empty GSAS-II constraint");
            if (terms.size() == 4 && record.text(terms.back()) == "h") {
                out.holds.push_back(resolve(terms.front()));
                continue;
            }
            require(terms.size() >= 5 && record.text(terms.back()) == "e",
                    "unsupported GSAS-II constraint type");
            ConstraintRow read{std::string(scope), {}, {}};
            for (std::size_t j = 0; j + 3 < terms.size(); ++j) {
                add_equivalence_term(read, resolve(terms[j]));
            }
            out.rows.push_back(std::move(read));
        }
    }
    return out;
}

// The member `key` of a JSON object, which must be there.
json::Value& member(json::Value& object, const std::string& key) {
    auto& members = std::get<json::Object>(object.data);
    const auto found = std::find_if(members.begin(), members.end(), [&](const auto& m) { return m.first == key; });
    require(found != members.end(), "missing GSAS-II value " + key);
    return found->second;
}

// Where edi keeps the refine flag of a GSAS-II value, and the values that share that flag: GSAS-II's X flag moves
// a site's three coordinates, its U flag the six anisotropic terms, its cell flag every cell term.
struct Flag {
    std::function<bool()> refined;
    std::function<void()> clear;
    std::string shared;  // empty, or the key the values sharing the flag have in common
    std::vector<std::string> sharing;  // the GSAS-II names sharing it
};

// The flag of a [value, flag] pair.
Flag pair_flag(json::Value& pair) {
    auto* flag = &std::get<json::Array>(pair.data).at(1);
    return {[flag] { return flag->boolean("refine flag"); }, [flag] { *flag = false; }, {}, {}};
}

// The flag of a value of the pattern `source` itself: its scale, a sample displacement or an instrument term.
std::optional<Flag> pattern_flag(json::Value& source, const std::string& name) {
    auto& sample = member(source, "sample");
    if (name == "Scale") return pair_flag(member(sample, "scale"));
    if (name == "DisplaceX") return pair_flag(member(sample, "displace_x"));
    if (name == "DisplaceY") return pair_flag(member(sample, "displace_y"));
    auto& instrument = member(source, "instrument");
    const std::string key = name == "Lam1"          ? "Lam"
                            : name == "I(L2)/I(L1)" ? "ratio"
                            : name == "Polariz."    ? "polarization"
                                                    : name;
    if (instrument.get(key).is_null()) return std::nullopt;
    return pair_flag(member(instrument, key));
}

// The flag of a value the phase `phase` has in the pattern `source`: its scale, or a size or strain term.
std::optional<Flag> phase_link_flag(json::Value& source, const json::Value& phase, const std::string& name) {
    const auto p = static_cast<std::size_t>(phase.number("phase"));
    auto& links = std::get<json::Array>(member(source, "links").data);
    const auto link = std::find_if(links.begin(), links.end(), [&](const json::Value& l) {
        return static_cast<std::size_t>(l.at("phase_index").number("phase index")) == p;
    });
    if (link == links.end()) return std::nullopt;
    if (name == "Scale") return pair_flag(member(*link, "phase_scale"));
    for (const auto& [kind, mirror] : {std::pair{"Size", "size_refine"}, std::pair{"Mustrain", "strain_refine"}}) {
        const std::string prefix = std::string(kind) + ";";
        if (!name.starts_with(prefix)) continue;
        auto& model = member(*link, kind == std::string("Size") ? "size" : "mustrain");
        const auto suffix = name.substr(prefix.size());
        json::Value* flag = nullptr;
        json::Value* also = nullptr;
        if (suffix == "i" || suffix == "a" || suffix == "mx") {
            const std::size_t k = suffix == "i" ? 0 : suffix == "a" ? 1 : 2;
            flag = &std::get<json::Array>(member(model, "refine").data).at(k);
            if (k == 0) also = &member(*link, mirror);
        } else {
            auto& terms = std::get<json::Array>(member(model, "terms_refine").data);
            if (suffix.empty() || !std::ranges::all_of(suffix, [](char c) { return c >= '0' && c <= '9'; }))
                return std::nullopt;
            const auto k = static_cast<std::size_t>(std::stoul(suffix));
            if (k >= terms.size()) return std::nullopt;
            flag = &terms[k];
        }
        return Flag{[flag] { return flag->boolean("refine flag"); },
                    [flag, also] {
                        *flag = false;
                        if (also != nullptr) *also = false;
                    },
                    {},
                    {}};
    }
    return std::nullopt;
}

// The flag of a cell term of `structure`, which all its cell terms share.
std::optional<Flag> cell_flag(json::Value& structure, const json::Value& phase, const std::string& name) {
    static const std::vector<std::string> cell{"A0", "A1", "A2", "A3", "A4", "A5"};
    if (std::find(cell.begin(), cell.end(), name) == cell.end()) return std::nullopt;
    auto* flag = &member(structure, "cell_refine");
    return Flag{[flag] { return flag->boolean("cell refine flag"); }, [flag] { *flag = false; },
                json::write(phase) + "cell", {}};
}

// The flag of a moment component of the site `label`.
std::optional<Flag> moment_flag(json::Value& structure, const std::string& label, const std::string& name) {
    auto& moments = std::get<json::Array>(member(member(structure, "magnetic"), "moments").data);
    for (auto& row : moments) {
        auto& fields = std::get<json::Array>(row.data);
        if (fields.at(0).string("magnetic site") != label) continue;
        auto* flag = &std::get<json::Array>(fields.at(5).data).at(static_cast<std::size_t>(name.back() - 'x'));
        return Flag{[flag] { return flag->boolean("moment refine flag"); }, [flag] { *flag = false; }, {}, {}};
    }
    return std::nullopt;
}

// The flag of a coordinate, the occupancy or a displacement of the site `label`.
std::optional<Flag> site_flag(json::Value& structure, const json::Value& phase, const std::string& label,
                              const std::string& name) {
    const json::Array& atoms = std::get<json::Array>(member(structure, "atoms").data);
    auto& flags = std::get<json::Array>(member(structure, "atom_flags").data);
    for (std::size_t k = 0; k < atoms.size(); ++k) {
        if (atoms[k].array("atom")[0].string("site label") != label) continue;
        auto* text = &flags.at(k);
        const auto letter = [&](char c, std::string shared, std::vector<std::string> sharing) -> Flag {
            return {[text, c] { return text->string("site flags").find(c) != std::string::npos; },
                    [text, c] {
                        auto value = text->string("site flags");
                        std::erase(value, c);
                        *text = value;
                    },
                    std::move(shared), std::move(sharing)};
        };
        const auto site = json::write(phase) + label;
        if (name == "dAx" || name == "dAy" || name == "dAz") return letter('X', site + "X", {"dAx", "dAy", "dAz"});
        if (name == "Afrac") return letter('F', {}, {});
        if (name == "AUiso") return letter('U', {}, {});
        if (name.size() == 4 && name.starts_with("AU"))
            return letter('U', site + "U", {"AU11", "AU22", "AU33", "AU12", "AU13", "AU23"});
        return std::nullopt;
    }
    return std::nullopt;
}

// The refine flag of the value `term` names in the bundle's phases and histograms, or none when edi has no place
// for that value.
std::optional<Flag> flag_of(const Term& term, json::Array& phases, json::Array& histograms) {
    const auto& name = term.variable[0].second.string("name");
    const auto& phase = term.variable[1].second;
    const auto& histogram = term.variable[2].second;
    const auto& atom = term.variable[3].second;
    if (!histogram.is_null()) {
        auto& source = histograms.at(static_cast<std::size_t>(histogram.number("histogram")));
        if (phase.is_null()) {
            return pattern_flag(source, name);
        }
        return phase_link_flag(source, phase, name);
    }
    const double marked = phase.number("phase");
    auto& structure = phases.at(static_cast<std::size_t>(marked < 0 ? -marked - 1 : marked));
    if (atom.is_null()) {
        return cell_flag(structure, phase, name);
    }
    const auto& label = atom.string("constraint site");
    if (marked < 0) {
        return moment_flag(structure, label, name);
    }
    return site_flag(structure, phase, label, name);
}

// The cell terms GSAS-II varies for a Laue class, in the groups its own equivalences join (GSASIIstrIO.cellVary):
// holding one term of a group holds the group.
std::vector<std::vector<std::string>> cell_groups(const std::string& laue, const std::string& axis) {
    if (laue == "-1") return {{"A0"}, {"A1"}, {"A2"}, {"A3"}, {"A4"}, {"A5"}};
    if (laue == "2/m") return {{"A0"}, {"A1"}, {"A2"}, {axis == "a" ? "A5" : axis == "b" ? "A4" : "A3"}};
    if (laue == "mmm") return {{"A0"}, {"A1"}, {"A2"}};
    if (laue == "4/m" || laue == "4/mmm") return {{"A0", "A1"}, {"A2"}};
    if (laue == "6/m" || laue == "6/mmm" || laue == "3m1" || laue == "31m" || laue == "3")
        return {{"A0", "A1", "A3"}, {"A2"}};
    if (laue == "3R" || laue == "3mR") return {{"A0", "A1", "A2"}, {"A3", "A4", "A5"}};
    if (laue == "m3m" || laue == "m3") return {{"A0", "A1", "A2"}};
    refuse("unsupported GSAS-II Laue class " + laue);
}

// The groups of a site's coordinates, anisotropic terms or moment components GSAS-II's own symmetry equivalences
// join, and the terms the symmetry fixes: each group is the terms one free direction moves, led by its first.
struct SiteTies {
    std::vector<std::vector<std::size_t>> groups;
    std::set<std::size_t> fixed;
};

// GSAS-II's own table for a stored site symmetry code (GSASIIspc.GetCSxinel, GetCSuinel): per term 0 when fixed,
// else its group's number. None when the code is not in the table.
std::optional<SiteTies> stored_ties(const json::Value& code, bool tensor) {
    if (code.is_null()) return std::nullopt;
    const auto& entry = gsas_ii_tables().at("site_vary").get(code.string("site symmetry code"));
    if (entry.is_null()) return std::nullopt;
    const auto& ids = entry.array("site vary").at(tensor ? 1 : 0).array("site vary ids");
    SiteTies out;
    std::map<double, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const double id = ids[i].number("site vary id");
        if (id == 0) {
            out.fixed.insert(i);
        } else {
            groups[id].push_back(i);
        }
    }
    for (auto& [id, group] : groups) out.groups.push_back(std::move(group));
    return out;
}

enum class SiteKind { coordinates, tensor, moment };

// The same worked out from the operators that keep the site in place, within GSAS-II's tolerance (GSASIIspc.SytSym):
// what GSAS-II does when a site has no stored code it knows, and always for a moment (GSASIIstrIO.GetPhaseData).
// A moment turns with the operator's determinant and its spin flip. In a trigonal or hexagonal group a site within
// the tolerance of (1/3, 2/3) or (2/3, 1/3) is first moved onto it, as GSAS-II does (GSASIIspc.GenAtom).
SiteTies site_ties(const json::Array& operators, std::array<double, 3> xyz, SiteKind kind, const std::string& laue) {
    for (auto& x : xyz) x -= std::floor(x);
    if (laue.starts_with('3') || laue.starts_with('6')) {
        const double a = std::nearbyint(3. * xyz[0]), b = std::nearbyint(3. * xyz[1]);
        const bool third = (a == 1. && b == 2.) || (a == 2. && b == 1.);
        if (third && std::abs(xyz[0] - a / 3.) <= 2.e-4 + 1.e-5 * a / 3. &&
            std::abs(xyz[1] - b / 3.) <= 2.e-4 + 1.e-5 * b / 3.) {
            xyz[0] = a / 3.;
            xyz[1] = b / 3.;
        }
    }
    static const std::array<std::pair<std::size_t, std::size_t>, 6> pairs{
        {{0, 0}, {1, 1}, {2, 2}, {0, 1}, {0, 2}, {1, 2}}};
    const bool tensor = kind == SiteKind::tensor;
    const std::size_t n = tensor ? 6 : 3;
    std::vector<std::vector<double>> rows;
    for (const auto& op : operators) {
        const auto& v = op.array("operator");
        std::array<std::array<double, 3>, 3> r{};
        bool kept = true;
        for (std::size_t i = 0; i < 3; ++i) {
            double y = v.at(9 + i).number("translation");
            for (std::size_t j = 0; j < 3; ++j) {
                r[i][j] = v.at(3 * i + j).number("rotation");
                y += r[i][j] * xyz[j];
            }
            const double d = y - xyz[i];
            if (std::abs(d - std::nearbyint(d)) > 2.e-4 + 1.e-5 * std::abs(xyz[i])) kept = false;
        }
        if (!kept) continue;
        double factor = 1.;
        if (kind == SiteKind::moment) {
            const double det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) -
                               r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
                               r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
            factor = det * v.at(12).number("spin");
        }
        // A kept operator leaves a coordinate shift d with R d = d, a tensor with R U R^T = U, and a moment with
        // s det(R) R m = m.
        for (std::size_t a = 0; a < n; ++a) {
            std::vector<double> row(n, 0.);
            if (!tensor) {
                for (std::size_t j = 0; j < 3; ++j) row[j] = factor * r[a][j];
            } else {
                const auto [i, j] = pairs[a];
                for (std::size_t c = 0; c < 6; ++c) {
                    const auto [k, l] = pairs[c];
                    row[c] = k == l ? r[i][k] * r[j][k] : r[i][k] * r[j][l] + r[i][l] * r[j][k];
                }
            }
            row[a] -= 1.;
            rows.push_back(std::move(row));
        }
    }
    // Reduce from the last term, so the free terms, which lead their groups, are the first ones.
    std::vector<std::size_t> pivots;
    std::vector<bool> pivot(n, false);
    for (std::size_t c = n; c-- > 0;) {
        const std::size_t rank = pivots.size();
        std::size_t best = rank;
        for (std::size_t i = rank; i < rows.size(); ++i) {
            if (std::abs(rows[i][c]) > std::abs(rows[best][c])) best = i;
        }
        if (best >= rows.size() || std::abs(rows[best][c]) < 1.e-6) continue;
        std::swap(rows[rank], rows[best]);
        const double lead = rows[rank][c];
        for (auto& x : rows[rank]) x /= lead;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (i == rank) continue;
            const double f = rows[i][c];
            for (std::size_t k = 0; k < n; ++k) rows[i][k] -= f * rows[rank][k];
        }
        pivots.push_back(c);
        pivot[c] = true;
    }
    SiteTies out;
    std::set<std::size_t> grouped;
    for (std::size_t f = 0; f < n; ++f) {
        if (pivot[f]) continue;
        std::vector<std::size_t> group{f};
        for (std::size_t k = 0; k < pivots.size(); ++k) {
            if (std::abs(rows[k][f]) > 1.e-6) group.push_back(pivots[k]);
        }
        std::sort(group.begin(), group.end());
        grouped.insert(group.begin(), group.end());
        out.groups.push_back(std::move(group));
    }
    for (std::size_t c = 0; c < n; ++c) {
        if (!grouped.contains(c)) out.fixed.insert(c);
    }
    return out;
}

// GSAS-II's own symmetry equivalences for the nuclear phases, built as its fit builds them: the cell's Laue-class
// groups while the cell is refined (GSASIIstrIO.cellVary), a site's coordinate groups while its X flag is on and its
// anisotropic groups while its U flag is on (GSASIIstrIO.GetPhaseData); and the site terms the symmetry fixes,
// which are never in the fit.
struct SymmetryState {
    std::vector<ConstraintRow> rows;
    std::set<std::string> fixed;
    // The GSAS-II names a shared edi flag stands for, as GSAS-II varies them: every cell term of the Laue class, or
    // a site's coordinates or anisotropic terms the symmetry leaves free.
    std::map<std::string, std::set<std::string>> shared;
};

SymmetryState symmetry_state(const json::Array& phases) {
    SymmetryState out;
    const auto term = [](double phase, const json::Value& atom, const std::string& name) {
        Term t;
        t.multiplier = 1.;
        t.variable = Object{{"name", name}, {"phase", phase}, {"histogram", json::Value()}, {"atom", atom}};
        t.key = json::write(t.variable);
        t.raw = t.key;
        return t;
    };
    const auto add = [&](std::vector<Term> group) {
        if (group.size() < 2) return;
        out.rows.push_back(ConstraintRow{"Symmetry", group, std::move(group)});
    };
    for (std::size_t p = 0; p < phases.size(); ++p) {
        const auto& phase = phases[p];
        const double index = static_cast<double>(p);
        const auto& unique = phase.get("unique_axis");
        const auto groups = cell_groups(phase.at("laue").string("Laue class"),
                                        unique.is_null() ? std::string() : unique.string("unique axis"));
        auto& cell = out.shared[json::write(json::Value(index)) + "cell"];
        for (const auto& group : groups) {
            cell.insert(group.begin(), group.end());
            if (!phase.at("cell_refine").boolean("cell refine flag")) continue;
            std::vector<Term> terms;
            terms.reserve(group.size());
            for (const auto& name : group) terms.push_back(term(index, json::Value(), name));
            add(std::move(terms));
        }
        const auto& operators = phase.at("operators").array("operators");
        const auto& atoms = phase.at("atoms").array("atoms");
        const auto& flags = phase.at("atom_flags").array("atom flags");
        const auto& codes = phase.get("site_codes");
        for (std::size_t k = 0; k < atoms.size(); ++k) {
            const auto& atom = atoms[k].array("atom");
            const auto label = json::Value(atom[0].string("site label"));
            const std::array<double, 3> xyz{atom[2].number("x"), atom[3].number("y"), atom[4].number("z")};
            const auto& letters = flags.at(k).string("site flags");
            const auto site = json::write(json::Value(index)) + atom[0].string("site label");
            const auto& code = codes.is_null() ? json::Value() : codes.array("site codes").at(k);
            static const std::array<const char*, 3> coordinates{"dAx", "dAy", "dAz"};
            static const std::array<const char*, 6> tensor{"AU11", "AU22", "AU33", "AU12", "AU13", "AU23"};
            for (const bool anisotropic : {false, true}) {
                if (anisotropic && atom.size() != 13) continue;
                // GSAS-II reads the stored code, and works the symmetry out again only when it does not know it.
                const auto ties = stored_ties(code, anisotropic)
                                      .value_or(site_ties(operators, xyz,
                                                          anisotropic ? SiteKind::tensor : SiteKind::coordinates,
                                                          phase.at("laue").string("Laue class")));
                const auto name = [&](std::size_t i) { return std::string(anisotropic ? tensor[i] : coordinates[i]); };
                auto& free = out.shared[site + (anisotropic ? "U" : "X")];
                for (const auto i : ties.fixed) out.fixed.insert(term(index, label, name(i)).key);
                const bool on = letters.find(anisotropic ? 'U' : 'X') != std::string::npos;
                for (const auto& group : ties.groups) {
                    std::vector<Term> terms;
                    for (const auto i : group) {
                        free.insert(name(i));
                        terms.push_back(term(index, label, name(i)));
                    }
                    if (on) add(std::move(terms));
                }
            }
        }
        // A magnetic phase's moments, while its M flag is on: the symmetry with spin flips, worked out from the
        // site as GSAS-II does. The moment values carry the negative phase index edi gives them.
        const auto& magnetic = phase.get("magnetic");
        if (magnetic.is_null()) continue;
        const auto& operations = magnetic.at("operations").array("magnetic operations");
        for (const auto& row : magnetic.at("moments").array("moments")) {
            const auto& fields = row.array("moment");
            const auto& name = fields.at(0).string("magnetic site");
            const auto atom = std::find_if(atoms.begin(), atoms.end(), [&](const json::Value& a) {
                return a.array("atom")[0].string("site label") == name;
            });
            require(atom != atoms.end(), "a magnetic site has no nuclear site");
            const auto& a = atom->array("atom");
            const auto ties =
                site_ties(operations, {a[2].number("x"), a[3].number("y"), a[4].number("z")}, SiteKind::moment,
                          phase.at("laue").string("Laue class"));
            static const std::array<const char*, 3> axes{"AMx", "AMy", "AMz"};
            const double moment_phase = -index - 1.;
            for (const auto i : ties.fixed) out.fixed.insert(term(moment_phase, json::Value(name), axes[i]).key);
            const bool on = std::ranges::any_of(fields.at(5).array("moment flags"),
                                                [](const json::Value& f) { return f.boolean("moment flag"); });
            for (const auto& group : ties.groups) {
                std::vector<Term> terms;
                terms.reserve(group.size());
                for (const auto i : group) terms.push_back(term(moment_phase, json::Value(name), axes[i]));
                if (on) add(std::move(terms));
            }
        }
    }
    return out;
}

// The GSAS-II name of the value a term names.
const std::string& name_of(const Term& t) { return t.variable[0].second.string("name"); }

// Saved equivalences that share a value GSAS-II recasts as linear constraints solved with the holds
// (GSASIImapvars.CheckEquivalences); edi has no exact form for that, so such a set is refused by that value.
void refuse_overlapping_rows(const ReadConstraints& read) {
    std::map<std::string, int> dependents;
    std::set<std::string> sources;
    for (const auto& row : read.rows) {
        sources.insert(row.terms.front().raw);
        for (std::size_t k = 1; k < row.terms.size(); ++k) ++dependents[row.terms[k].raw];
    }
    for (const auto& row : read.rows) {
        for (std::size_t k = 1; k < row.terms.size(); ++k) {
            const auto& t = row.terms[k];
            if (dependents[t.raw] > 1 || sources.contains(t.raw)) {
                refuse("GSAS-II equivalences overlap on " + name_of(t) +
                       " (it follows two values, or follows one and leads another), which GSAS-II solves as "
                       "linear constraints that EasyDiffraction does not read; join them into one equivalence");
            }
        }
    }
}

// The same rule across a saved equivalence and one of GSAS-II's own symmetry equivalences: a value that follows
// in one and follows or leads in the other is recast; two that only share their leading value are not
// (GSASIImapvars.CheckEquivalences). A magnetic copy's row, which is one edi value, ties nothing.
void refuse_symmetry_overlap(const ReadConstraints& read, const SymmetryState& symmetry) {
    std::set<std::string> followers, leaders;
    for (const auto& row : symmetry.rows) {
        leaders.insert(row.terms.front().key);
        for (std::size_t k = 1; k < row.terms.size(); ++k) followers.insert(row.terms[k].key);
    }
    for (const auto& row : read.rows) {
        if (row.distinct.size() < 2) continue;
        for (std::size_t k = 0; k < row.terms.size(); ++k) {
            const auto& t = row.terms[k];
            if (followers.contains(t.raw) || (k > 0 && leaders.contains(t.raw))) {
                refuse("a GSAS-II equivalence on " + name_of(t) +
                       " overlaps GSAS-II's own symmetry equivalence, which GSAS-II solves as linear constraints "
                       "that EasyDiffraction does not read");
            }
        }
    }
}

// Whether GSAS-II varies the cell term `t` in the Laue class of its phase.
bool in_laue_class(const Term& t, const json::Array& phases) {
    const auto& structure = phases.at(static_cast<std::size_t>(std::abs(t.variable[1].second.number("phase"))));
    const auto& unique = structure.get("unique_axis");
    bool listed = false;
    for (const auto& group : cell_groups(structure.at("laue").string("Laue class"),
                                         unique.is_null() ? std::string() : unique.string("unique axis"))) {
        listed = listed || std::find(group.begin(), group.end(), name_of(t)) != group.end();
    }
    return listed;
}

// Whether GSAS-II's own refine flag of the value `t` is on; `f` is where edi keeps that flag, if it does.
bool refined_in_gsas(const Term& t, const std::optional<Flag>& f) {
    bool on = false;
    if (f) {
        on = f->refined();
    } else if (t.refined.has_value()) {
        on = *t.refined;
    } else {
        refuse("a GSAS-II constraint on " + name_of(t) + " is not read: EasyDiffraction has no value for it");
    }
    if (on && !f) {
        refuse("a GSAS-II constraint on " + name_of(t) + " is not read: GSAS-II refines it, and "
               "EasyDiffraction has no value for it");
    }
    return on;
}

// Adds an equivalence GSAS-II applies: to `adp_ties` when it makes isotropic displacements equal, else to `relations`.
void add_relation(const ConstraintRow& row, bool magnetic, Array& adp_ties, Array& relations,
                  std::vector<std::string>& written) {
    const auto& distinct = row.distinct;
    // Equal isotropic displacements, the ties edi read before.
    const bool adp = row.scope == "Phase" && !magnetic && std::ranges::all_of(distinct, [&](const Term& t) {
        return t.multiplier == 1. && name_of(t) == "AUiso";
    });
    if (adp) {
        Array group;
        for (const auto& t : distinct) {
            group.emplace_back(Array{t.variable[1].second, t.variable[3].second});
        }
        adp_ties.emplace_back(std::move(group));
        return;
    }
    Array relation;
    for (const auto& t : distinct) relation.emplace_back(Array{t.multiplier, t.variable});
    // A row repeated as written is read once; it proves no pairing.
    const auto text = json::write(relation);
    if (std::find(written.begin(), written.end(), text) != written.end()) return;
    written.push_back(text);
    relations.emplace_back(Object{{"group", row.scope}, {"terms", std::move(relation)}});
}

// Refuses a flag several values share when GSAS-II holds some of them and refines the others. `reached` holds, per
// shared flag, one held value and the names of all the held ones.
void refuse_partly_held_flags(
    const std::map<std::string, std::pair<const Term*, std::set<std::string>>>& reached,
    const SymmetryState& symmetry) {
    for (const auto& [shared, item] : reached) {
        const auto& [term, names] = item;
        const auto found = symmetry.shared.find(shared);
        require(found != symmetry.shared.end(), "a GSAS-II hold names a value of an unknown site");
        const auto& atom = term->variable[3].second;
        const std::string where = atom.is_null() ? std::string() : " of the site " + atom.string("site");
        for (const auto& name : found->second) {
            if (!names.contains(name)) {
                refuse(detail::joined({"GSAS-II holds ", *names.begin(), where, " but refines ", name,
                    ", which EasyDiffraction refines with the same flag"}));
            }
        }
    }
}

// GSAS-II's equivalences and holds, decided as GSASIImapvars.CheckEquivalences decides them, on the bundle's
// phases and histograms before anything is converted. First GSAS-II's whole fit is built: its own symmetry
// equivalences and fixed terms, and from them and every refine flag the set of values it varies, once. Then, in
// its order: each hold on a varied value holds it; each equivalence (the saved ones, then GSAS-II's own, as GSAS-II
// stores them) naming a held value or one GSAS-II does not vary holds its varied values and is not applied; the others
// are applied. Each held value's own flag is cleared, and a flag several values share only when GSAS-II holds every
// one of them it varies; what edi cannot place exactly is refused by name.
Object settle_constraints(const ReadConstraints& read, json::Array& phases, json::Array& histograms,
                          bool magnetic) {
    const auto symmetry = symmetry_state(phases);
    refuse_overlapping_rows(read);
    // Where edi keeps each value's flag, read once.
    std::map<std::string, std::optional<Flag>> flags;
    const auto flag = [&](const Term& t) -> const std::optional<Flag>& {
        auto found = flags.find(t.key);
        if (found == flags.end()) found = flags.emplace(t.key, flag_of(t, phases, histograms)).first;
        return found->second;
    };
    // The set of values GSAS-II varies, derived once from the whole fit: in the fit, not fixed by symmetry, a cell
    // term only of the Laue class, and its own refine flag on. A value edi leaves out once fixed (a zero instrument,
    // sample or phase-link term) is judged by GSAS-II's own flag.
    std::map<std::string, bool> varied_set;
    const auto judge = [&](const Term& t) {
        if (varied_set.contains(t.key)) return;
        bool on = t.active && !symmetry.fixed.contains(t.key);
        if (on && t.variable[2].second.is_null() && t.variable[3].second.is_null() && name_of(t).size() == 2 &&
            name_of(t)[0] == 'A') {
            on = in_laue_class(t, phases);
        }
        if (on) {
            on = refined_in_gsas(t, flag(t));
        }
        varied_set.emplace(t.key, on);
    };
    for (const auto& t : read.holds) judge(t);
    for (const auto& row : symmetry.rows) {
        for (const auto& t : row.terms) judge(t);
    }
    for (const auto& row : read.rows) {
        for (const auto& t : row.terms) judge(t);
    }
    const auto varied = [&](const Term& t) { return varied_set.at(t.key); };
    refuse_symmetry_overlap(read, symmetry);

    std::map<std::string, Term> held;
    const auto hold = [&](const Term& t) {
        if (varied(t)) held.try_emplace(t.key, t);  // a hold on a value GSAS-II does not vary changes nothing
    };
    for (const auto& t : read.holds) hold(t);
    const auto settles = [&](const ConstraintRow& row) {
        if (std::ranges::none_of(row.terms, [&](const Term& t) { return held.contains(t.key) || !varied(t); }))
            return false;
        for (const auto& t : row.terms) hold(t);
        return true;
    };
    Array adp_ties, relations;
    std::vector<std::string> written;
    for (const auto& row : read.rows) {
        if (settles(row)) continue;
        if (row.distinct.size() < 2) continue;  // the magnetic phase's copy of a nuclear value
        add_relation(row, magnetic, adp_ties, relations, written);
    }
    // GSAS-II stores its own symmetry equivalences after the saved ones; native symmetry applies the rest.
    for (const auto& row : symmetry.rows) settles(row);
    // A flag several values share is cleared only when GSAS-II holds every value it varies under that flag.
    std::map<std::string, std::pair<const Term*, std::set<std::string>>> reached;
    for (const auto& [key, t] : held) {
        const auto& f = flag(t);
        if (!f || f->shared.empty()) continue;
        reached.try_emplace(f->shared, &t, std::set<std::string>{}).first->second.second.insert(name_of(t));
    }
    refuse_partly_held_flags(reached, symmetry);
    for (const auto& [key, t] : held) {
        if (const auto& f = flag(t)) f->clear();
    }
    return Object{{"adp_ties", std::move(adp_ties)}, {"relations", std::move(relations)}};
}

// The independent cell terms GSAS-II refines for a Laue class: A0..A5 are a*², b*², c*², 2a*b*, 2a*c*, 2b*c*.
std::vector<std::string> cell_terms(const std::string& laue, const std::string& axis) {
    if (laue == "m3" || laue == "m3m") return {"A0"};
    if (laue == "3R" || laue == "3mR") return {"A0", "A3"};
    if (laue == "4/m" || laue == "4/mmm" || laue == "3" || laue == "3m1" || laue == "31m" || laue == "6/m" ||
        laue == "6/mmm") {
        return {"A0", "A2"};
    }
    if (laue == "mmm") return {"A0", "A1", "A2"};
    if (laue == "2/m") return {"A0", "A1", "A2", axis == "a" ? "A5" : axis == "c" ? "A3" : "A4"};
    return {"A0", "A1", "A2", "A3", "A4", "A5"};
}

// A magnetic phase is read as the magnetic part of its nuclear phase, which edi holds once, so every value the two
// refine must be one value in GSAS-II: an equivalence that holds the magnetic copy to the nuclear value. Equal values
// and flags do not prove it, since two equal free values can move apart. The cell and each pattern's scale and widths
// are checked here; the sites once the import knows which directions symmetry leaves free.
void check_paired_phase(const Records& record, const MagneticPhase& magnetic, const Object& nuclear,
                        const std::vector<std::pair<std::string, const Sequence*>>& powders) {
    std::set<std::string> paired;
    for (const auto& [key, value] : *magnetic.model) {
        if (key != "paired") continue;
        for (const auto& row : value.array("magnetic pairings")) paired.insert(json::write(row));
    }
    const auto proven = [&](const std::string& name, const json::Value& histogram) {
        return paired.contains(json::write(Array{name, json::Value(), histogram}));
    };
    const auto field = [&](const char* key) -> const json::Value& {
        return std::find_if(nuclear.begin(), nuclear.end(), [&](const auto& item) { return item.first == key; })
            ->second;
    };
    const auto phase_name = field("name").string("phase name");
    if (field("cell_refine").boolean("cell refine flag")) {
        for (const auto& term : cell_terms(field("laue").string("Laue class"), field("unique_axis").string("axis"))) {
            require(proven(term, json::Value()),
                    detail::joined({"the magnetic phase of ", phase_name, " refines its cell term ", term,
                        " without an equivalence to the nuclear cell"}));
        }
    }
    for (std::size_t h = 0; h < powders.size(); ++h) {
        const auto& name = powders[h].first;
        // The magnetic phase's own link, when GSAS-II uses it: an unused link adds nothing to the fit.
        if (!in_use(record, magnetic.id, name)) continue;
        const auto link = record.field(record.field(magnetic.id, "Histograms"), name);
        const json::Value histogram(static_cast<double>(h));
        const auto require_pair = [&](const std::string& term) {
            require(proven(term, histogram), detail::joined({"the magnetic phase of ", phase_name, " refines ", term,
                " in ", name, " without an equivalence to the nuclear phase"}));
        };
        if (parameter(record, link, "Scale")[1].boolean("scale flag")) require_pair("Scale");
        // The terms GSAS-II varies for the selected model (GSASIIstrIO.GetHistogramPhaseData): mx always; the
        // isotropic value for isotropic and uniaxial; the axial value for uniaxial; the numbered terms otherwise.
        for (const char* kind : {"Size", "Mustrain"}) {
            const auto model = broadening(record, link, kind);
            const auto entry = [&](const char* key) -> const json::Value& {
                return std::find_if(model.begin(), model.end(), [&](const auto& item) { return item.first == key; })
                    ->second;
            };
            const auto& selected = entry("model").string("broadening model");
            const auto& flags = entry("refine").array("refine flags");
            const auto flag = [&](std::size_t k) { return flags[k].boolean("refine flag"); };
            if (flag(2)) require_pair(std::string(kind) + ";mx");
            if (selected == "isotropic" || selected == "uniaxial") {
                if (flag(0)) require_pair(std::string(kind) + ";i");
                if (selected == "uniaxial" && flag(1)) require_pair(std::string(kind) + ";a");
            } else {
                const auto& terms = entry("terms_refine").array("term flags");
                for (std::size_t k = 0; k < terms.size(); ++k) {
                    if (terms[k].boolean("refine flag")) require_pair(std::string(kind) + ";" + std::to_string(k));
                }
            }
        }
    }
}

// The points of the calculated peaks GSAS-II stored for a constant-wavelength pattern, added up over the fit range and
// divided by the reflection intensities it stored with them: this tells the rule of its scale (ADR-0097). None when the
// pattern was never calculated.
std::optional<double> peak_sum(const Records& record, const Sequence& members, const std::string& name) {
    const auto lists = std::find_if(members.begin(), members.end(), [&](Id member) {
        return record.text(record.sequence(member).at(0)) == "Reflection Lists";
    });
    if (lists == members.end()) return std::nullopt;
    const auto& range = record.sequence(record.sequence(entry(record, members, "Limits")).at(1));
    const auto inside = [low = record.number(range.at(0)), high = record.number(range.at(1))](double x) {
        return x >= low && x <= high;
    };

    // Columns: x, observed, weight, calculated, background, difference; one table, or a list of arrays.
    const auto data = record.sequence(entry(record, members, name)).at(1);
    const auto* table = std::get_if<gpx::Array>(&record.value(data));
    if ((table != nullptr ? table->shape.at(0) : record.sequence(data).size()) < 5) return std::nullopt;
    const auto count = table != nullptr ? table->shape.at(1) : record.array(record.sequence(data)[0]).shape.at(0);
    const auto point = [&](std::size_t column, std::size_t i) {
        return table != nullptr ? record.element(*table, column * count + i)
                                : record.element(record.array(record.sequence(data)[column]), i);
    };
    double points = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (const double calculated = point(3, i); calculated != 0 && inside(point(0, i))) {
            points += calculated - point(4, i);
        }
    }
    if (points == 0) return std::nullopt;

    double intensities = 0;
    const auto& phases = record.dictionary(record.sequence(*lists).at(1)).pairs;
    for (std::size_t phase = 1; phase < phases.size(); phase += 2) {
        const auto list = record.find(phases[phase], "RefList");
        const auto* rows = list ? std::get_if<gpx::Array>(&record.value(*list)) : nullptr;
        if (rows == nullptr || rows->shape.size() != 2 || rows->shape[1] < 12) continue;
        for (std::size_t start = 0; start < rows->shape[0] * rows->shape[1]; start += rows->shape[1]) {
            // The position, the squared structure factor, and all that multiplies it, the scales included.
            if (inside(record.element(*rows, start + 5))) {
                intensities += record.element(*rows, start + 9) * record.element(*rows, start + 11);
            }
        }
    }
    const auto instrument = record.sequence(entry(record, members, "Instrument Parameters")).at(0);
    if (record.find(instrument, "Lam2")) {
        intensities *= 1 + record.number(record.sequence(record.field(instrument, "I(L2)/I(L1)")).at(1));
    }
    return intensities > 0 ? std::optional(points / intensities) : std::nullopt;
}

Array fit_limits(const Records& record, Id limits_id) {
    const auto& limits = record.sequence(limits_id);
    require(limits.size() >= 2, "missing GPX fit limits");
    Array result;
    for (std::size_t i = 1; i < limits.size(); ++i) {
        const auto& range = record.sequence(limits[i]);
        require(range.size() == 2, "invalid GPX fit limits");
        result.emplace_back(Array{record.number(range[0]), record.number(range[1])});
    }
    return result;
}

// The top-level sections of the file the import reads; `powders` holds each pattern under its name.
struct ProjectSections {
    const Sequence* phases = nullptr;
    std::vector<std::pair<std::string, const Sequence*>> powders;
    std::optional<Id> constraints;
    std::optional<Id> controls;
};

// Finds the sections among the file's top-level entries, and refuses a file with others that matter to the fit.
ProjectSections find_sections(const Records& record, const Sequence& roots) {
    ProjectSections out;
    for (const auto id : roots) {
        const auto& members = record.sequence(id);
        require(!members.empty(), "empty GPX top-level entry");
        const auto& head = record.sequence(members.front());
        require(head.size() == 2, "invalid GPX top-level entry");
        const auto& name = record.text(head[0]);
        if (name == "Phases") {
            require(!out.phases, "duplicate GPX phases section");
            out.phases = &members;
        } else if (name.starts_with("PWDR ")) {
            out.powders.emplace_back(name, &members);
        } else if (name == "Controls") {
            require(!out.controls && !active(record, head[1], "Seq Data"),
                    "unsupported GPX sequential setup");
            out.controls = head[1];
        } else if (name == "Constraints") {
            require(!out.constraints, "duplicate GPX constraints");
            out.constraints = head[1];
        } else if (name == "Restraints") {
            require(!restraints_active(record, head[1]), "unsupported active GPX Restraints");
        } else {
            require(name == "Notebook" || name == "Covariance" || name == "Rigid bodies",
                    "unsupported GPX tree entry " + name);
        }
    }
    require(out.phases && out.phases->size() > 1 && !out.powders.empty() && out.controls,
            "expected at least one phase and powder histogram");
    return out;
}

// Histograms another one adds as its fixed background are read with it, not as patterns of their own: they are
// taken out of `powders`.
std::vector<std::pair<std::string, const Sequence*>> take_background_patterns(
    const Records& record, std::vector<std::pair<std::string, const Sequence*>>& powders) {
    std::vector<std::pair<std::string, const Sequence*>> backgrounds;
    for (const auto& [name, members] : powders) {
        const auto model = background_model(record, entry(record, *members, "Background"));
        for (const auto& [key, value] : model) {
            if (key != "pattern") continue;
            const auto& target = value.string("background pattern");
            const auto found = std::find_if(powders.begin(), powders.end(),
                                            [&](const auto& item) { return item.first == target; });
            require(found != powders.end() && target != name, "missing GSAS-II background pattern " + target);
            if (std::none_of(backgrounds.begin(), backgrounds.end(),
                             [&](const auto& item) { return item.first == target; })) {
                backgrounds.push_back(*found);
            }
        }
    }
    std::erase_if(powders, [&](const auto& item) {
        return std::any_of(backgrounds.begin(), backgrounds.end(),
                           [&](const auto& other) { return other.first == item.first; });
    });
    require(!powders.empty(), "expected a measured powder histogram");
    return backgrounds;
}

// The nuclear phases, each with its model, and the magnetic ones by name.
struct ReadPhases {
    json::Array structures;
    std::vector<Id> ids;
    std::vector<std::string> names;
    std::vector<std::pair<std::string, Id>> magnetic;
};

// Reads the phases section, whose first item is its heading.
ReadPhases read_phases(const Records& record, const Sequence& phases) {
    ReadPhases out;
    for (std::size_t i = 1; i < phases.size(); ++i) {
        const auto& phase = record.sequence(phases[i]);
        require(phase.size() == 2, "invalid GPX phase entry");
        const auto general = record.field(phase[1], "General");
        if (record.text(record.field(general, "Type")) == "magnetic") {
            out.magnetic.emplace_back(record.text(phase[0]), phase[1]);
        } else {
            out.structures.emplace_back(phase_model(record, phase[1], record.text(phase[0])));
            out.ids.push_back(phase[1]);
            out.names.emplace_back(record.text(phase[0]));
        }
    }
    return out;
}

// Each magnetic phase pairs with the nuclear phase it is named after ("<name> magnetic"), or with the only one.
// `magnetic_models` receives their models, which the returned phases point to.
std::vector<MagneticPhase> pair_magnetic_phases(
    const Records& record, const std::vector<std::pair<std::string, Id>>& entries,
    const std::vector<std::string>& phase_names, const json::Array& structures,
    std::vector<Object>& magnetic_models) {
    std::vector<MagneticPhase> magnetics;
    magnetic_models.reserve(entries.size());
    for (const auto& [name, id] : entries) {
        auto nuclear = std::find_if(phase_names.begin(), phase_names.end(),
                                    [&](const std::string& n) { return n + " magnetic" == name; });
        if (nuclear == phase_names.end() && phase_names.size() == 1) nuclear = phase_names.begin();
        require(nuclear != phase_names.end(),
                "the magnetic phase " + name + " does not name the nuclear phase it belongs to");
        const auto index = static_cast<std::size_t>(nuclear - phase_names.begin());
        require(std::none_of(magnetics.begin(), magnetics.end(),
                             [&](const MagneticPhase& other) { return other.nuclear == index; }),
                "two magnetic phases pair with the nuclear phase " + *nuclear);
        magnetic_models.push_back(magnetic_model(record, id, std::get<Object>(structures[index].data)));
        magnetics.push_back({id, index, nullptr});
    }
    for (std::size_t i = 0; i < magnetics.size(); ++i) magnetics[i].model = &magnetic_models[i];
    return magnetics;
}

// Refuses a fixed background pattern a phase is fitted to, and a magnetic phase used without its nuclear phase.
void check_pattern_use(const Records& record, const Sequence& phases, const std::vector<Id>& phase_ids,
                       const std::vector<MagneticPhase>& magnetics,
                       const std::vector<std::pair<std::string, const Sequence*>>& backgrounds,
                       const std::vector<std::pair<std::string, const Sequence*>>& powders) {
    // Whether `phase` takes part in the histogram `name`.
    const auto uses = [&](Id phase, const std::string& name) { return in_use(record, phase, name); };
    for (const auto& [name, members] : backgrounds) {
        static_cast<void>(members);
        for (std::size_t i = 1; i < phases.size(); ++i) {
            require(!uses(record.sequence(phases[i])[1], name),
                    "the GSAS-II pattern " + name + " is both fitted and another pattern's fixed background");
        }
    }
    for (const auto& magnetic : magnetics) {
        for (const auto& [name, members] : powders) {
            static_cast<void>(members);
            require(!uses(magnetic.id, name) || uses(phase_ids[magnetic.nuclear], name),
                    "the magnetic phase is used in " + name + " without its nuclear phase");
        }
    }
}

// The project's constraints, read with the names, geometries and flags of its patterns; none without the section.
ReadConstraints read_project_constraints(const Records& record, std::optional<Id> constraints,
                                         const std::vector<Id>& phase_ids,
                                         const std::vector<MagneticPhase>& magnetics,
                                         const std::vector<Id>& histogram_ids,
                                         const std::vector<std::pair<std::string, const Sequence*>>& powders) {
    ReadConstraints read;
    std::vector<std::string> histogram_names, geometries;
    std::vector<std::map<std::string, bool>> instruments;
    std::vector<Id> samples, background_ids;
    for (const auto& [name, members] : powders) {
        histogram_names.push_back(name);
        samples.push_back(entry(record, *members, "Sample Parameters"));
        background_ids.push_back(entry(record, *members, "Background"));
        geometries.emplace_back(record.text(record.field(samples.back(), "Type")));
        auto& keys = instruments.emplace_back();
        const auto& parts = record.sequence(entry(record, *members, "Instrument Parameters"));
        require(!parts.empty(), "missing GPX instrument parameters");
        const auto& settings = record.dictionary(parts[0]).pairs;
        // GSAS-II's own refine flag, the third entry of a [value, initial, flag] row.
        for (std::size_t k = 0; k + 1 < settings.size(); k += 2) {
            const auto& key = record.text(settings[k]);
            keys.emplace(key, raw_flag(record, parts[0], key, 2).value_or(false));
        }
    }
    if (constraints) {
        read = read_constraints(record, *constraints, phase_ids, magnetics, histogram_ids, histogram_names,
                                geometries, instruments, samples, background_ids);
    }
    return read;
}

// The settings of each nuclear phase in the pattern `name`, which its magnetic phase must repeat.
json::Array pattern_links(const Records& record, const std::string& name, const std::string& mode,
                          const std::vector<Id>& phase_ids, const std::vector<MagneticPhase>& magnetics) {
    json::Array links;
    for (std::size_t i = 0; i < phase_ids.size(); ++i) {
        const auto histograms = record.field(phase_ids[i], "Histograms");
        if (!in_use(record, phase_ids[i], name)) continue;
        const auto link = record.field(histograms, name);
        auto model = phase_link(record, link);
        const auto paired = std::find_if(magnetics.begin(), magnetics.end(),
                                         [&](const MagneticPhase& m) { return m.nuclear == i; });
        if (paired != magnetics.end()) {
            require(mode == "PNC", "expected paired magnetic powder CW data");
            require(in_use(record, paired->id, name),
                    "the magnetic phase is not used with its nuclear phase in " + name);
            const auto other = record.field(record.field(paired->id, "Histograms"), name);
            require(json::write(model) == json::write(phase_link(record, other, true)),
                    "magnetic phase has independent scale or peak widths");
        }
        model.emplace_back("phase_index", static_cast<double>(i));
        links.emplace_back(std::move(model));
    }
    return links;
}

// A pattern's background, with the observations of the fixed background pattern it names.
Object pattern_background(const Records& record, const Sequence& members,
                          const std::vector<std::pair<std::string, const Sequence*>>& backgrounds) {
    auto background = background_model(record, entry(record, members, "Background"));
    for (auto& [key, value] : background) {
        if (key != "pattern") continue;
        const auto& target = value.string("background pattern");
        const auto& other = *std::find_if(backgrounds.begin(), backgrounds.end(),
                                          [&](const auto& item) { return item.first == target; })->second;
        background.emplace_back("pattern_observations", observations(record, entry(record, other, target)));
        break;
    }
    return background;
}

}  // namespace

json::Value decode_project(std::string_view bytes, const std::string& filename) {
    Records record(bytes);
    const auto roots = record.read();
    auto [phases, powders, constraints, controls] = find_sections(record, roots);
    const auto backgrounds = take_background_patterns(record, powders);
    require(phases->size() <= 129 && powders.size() <= 128, "too many GPX phases or banks");

    json::Array experiments;
    std::vector<Id> histogram_ids;
    histogram_ids.reserve(powders.size());
    for (const auto& [name, members] : powders) {
        histogram_ids.push_back(record.sequence(entry(record, *members, name)).at(0));
    }
    auto [structures, phase_ids, phase_names, magnetic_entries] = read_phases(record, *phases);
    std::vector<Object> magnetic_models;
    const auto magnetics = pair_magnetic_phases(record, magnetic_entries, phase_names, structures, magnetic_models);
    check_pattern_use(record, *phases, phase_ids, magnetics, backgrounds, powders);
    const auto read = read_project_constraints(record, constraints, phase_ids, magnetics, histogram_ids, powders);
    for (const auto& magnetic : magnetics) {
        check_paired_phase(record, magnetic, std::get<Object>(structures[magnetic.nuclear].data), powders);
    }
    for (std::size_t i = 0; i < magnetics.size(); ++i) {
        std::get<Object>(structures[magnetics[i].nuclear].data).emplace_back("magnetic", std::move(magnetic_models[i]));
    }
    for (const auto& [name, members] : powders) {
        std::string mode;
        auto instrument =
            instrument_model(record, entry(record, *members, "Instrument Parameters"), mode);
        auto sample = sample_model(record, entry(record, *members, "Sample Parameters"));
        auto links = pattern_links(record, name, mode, phase_ids, magnetics);
        auto background = pattern_background(record, *members, backgrounds);
        experiments.emplace_back(
            Object{{"name", name},
                   {"type", mode},
                   {"instrument", std::move(instrument)},
                   {"sample", std::move(sample)},
                   {"links", std::move(links)},
                   {"background", std::move(background)},
                   {"observations", observations(record, entry(record, *members, name))},
                   {"fit_limits", fit_limits(record, entry(record, *members, "Limits"))}});
        if (mode == "PNT") continue;
        if (const auto sum = peak_sum(record, *members, name)) {
            std::get<Object>(experiments.back().data).emplace_back("peak_sum", *sum);
        }
    }
    auto settled = settle_constraints(read, structures, experiments, !magnetics.empty());
    Object source{{"filename", filename}};
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): find_sections requires it
    if (const auto saved = record.find(*controls, "LastSavedUsing"); saved && !record.none(*saved)) {
        source.emplace_back("last_saved_using", record.text(*saved));
    }
    Object bundle{{"format", "gsas-ii-powder-v2"},
                  {"source", std::move(source)},
                  {"phases", std::move(structures)},
                  {"histograms", std::move(experiments)}};
    for (auto& item : settled) bundle.push_back(std::move(item));
    return bundle;
}
}  // namespace edi::gpx
