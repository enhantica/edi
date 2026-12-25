// SPDX-License-Identifier: BSD-3-Clause
// PANalytical XRDML files, versions 1.0 to 1.7 and 2.0 to 2.3, as Malvern Panalytical's published XRDMeasurement schemas
// define them. ADR-0141 says what is read and what is refused.
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "instrument_data_detail.hpp"
#include "joined_text.hpp"

namespace edi::detail {
namespace {

constexpr std::string_view kNamespace = "http://www.xrdml.com/XRDMeasurement/";

std::vector<double> number_list(const pugi::xml_node& node, const std::string& where, std::vector<std::string>* texts = nullptr) {
    std::vector<double> values;
    const std::string_view text = node.child_value();
    for (std::size_t from = text.find_first_not_of(" \t\r\n"); from != std::string_view::npos;) {
        const std::size_t to = text.find_first_of(" \t\r\n", from);
        values.push_back(field_number(text.substr(from, to - from), where));
        if (texts != nullptr) texts->emplace_back(text.substr(from, to - from));
        from = to == std::string_view::npos ? to : text.find_first_not_of(" \t\r\n", to);
    }
    return values;
}

// One value per point: a common value, or a list as long as the intensities.
std::optional<std::vector<double>> per_point(const pugi::xml_node& points, const char* common, const char* list,
                                             std::size_t count, const std::string& where) {
    if (const pugi::xml_node node = points.child(common)) return std::vector<double>(count, field_number(node.child_value(), where + " " + common));
    const pugi::xml_node node = points.child(list);
    if (!node) return std::nullopt;
    std::vector<double> values = number_list(node, where + " " + list);
    if (values.size() != count)
        throw IoError(where + " gives " + std::to_string(values.size()) + " " + list + " for " + std::to_string(count) +
                      " intensities");
    return values;
}

bool moves_two_theta(const std::string& axis) {
    return axis == "2Theta" || axis == "Gonio" || axis == "2Theta-Omega" || axis == "Omega-2Theta";
}

InstrumentScan read_scan(const pugi::xml_node& scan, int major, const std::string& where) {
    const std::string axis = scan.attribute("scanAxis").value();
    if (!moves_two_theta(axis))
        throw IoError(where + " is a '" + axis + "' scan, which does not move 2θ. Only 2Theta, Gonio, 2Theta-Omega and "
                      "Omega-2Theta scans are read.");
    const pugi::xml_node points = scan.child("dataPoints");
    const char* tag = major == 1 ? "intensities" : "counts";
    const pugi::xml_node stored = points.child(tag);
    if (!stored) throw IoError(where + " has no " + tag);
    if (points.child("commonDivergenceCorrection") || points.child("divergenceCorrections"))
        throw IoError(where + " holds divergence corrections, whose effect on the counts the format does not define");
    const std::vector<double> values = number_list(stored, where + " " + tag);
    const std::size_t count = values.size();
    if (count == 0) throw IoError(where + " holds no " + tag);
    pugi::xml_node positions;
    for (const pugi::xml_node& each : points.children("positions"))
        if (std::string_view(each.attribute("axis").value()) == "2Theta") positions = each;
    if (!positions) throw IoError(where + " gives no 2Theta positions");
    std::vector<double> x;
    std::vector<std::string> x_text;
    if (const pugi::xml_node list = positions.child("listPositions")) {
        x = number_list(list, where + " listPositions", &x_text);
        if (x.size() != count)
            throw IoError(where + " gives " + std::to_string(x.size()) + " positions for " + std::to_string(count) + " " + tag);
    } else {
        const double start = field_number(positions.child_value("startPosition"), where + " startPosition");
        const double end = field_number(positions.child_value("endPosition"), where + " endPosition");
        const double step = count > 1 ? (end - start) / static_cast<double>(count - 1) : 0.0;
        for (std::size_t i = 0; i < count; ++i) x.push_back(start + static_cast<double>(i) * step);
    }
    const std::vector<double> factors =
        per_point(points, "commonBeamAttenuationFactor", "beamAttenuationFactors", count, where).value_or(std::vector<double>(count, 1.0));
    const std::optional<std::vector<double>> times = per_point(points, "commonCountingTime", "countingTimes", count, where);
    InstrumentScan read;
    read.x_text = std::move(x_text);  // every point is kept, in order
    for (std::size_t i = 0; i < count; ++i) {
        const double a = factors[i];
        if (!(a > 0.0)) throw IoError(where + " has a beam attenuation factor that is not positive");
        if (times && !((*times)[i] > 0.0)) throw IoError(where + " has a counting time that is not positive");
        // In 1.x the stored intensity is the counts times the factor; in 2.x the counts as the detector gave them.
        if (major == 1) {
            if (!(values[i] >= 0.0)) throw IoError(where + " holds " + std::format("{:f}", values[i]) + ", which is not an intensity");
            read.x.push_back(x[i]);
            read.y.push_back(values[i]);
            read.sigma.push_back(std::sqrt(values[i] * a));
        } else {
            take_counts(read, values[i], x[i], where);
            read.y.back() *= a;
            read.sigma.back() *= a;
        }
    }
    if (times) per_second(read, *times);
    return read;
}

}  // namespace

bool is_xrdml(std::string_view head) {
    return head.find("<xrdMeasurements") != std::string_view::npos && head.find(kNamespace) != std::string_view::npos;
}

InstrumentData read_xrdml(const std::string& bytes, const std::string& file_name) {
    std::string where = file_name + " (PANalytical XRDML)";
    const pugi::xml_document document = parsed_xml(bytes, where);
    const pugi::xml_node root = document.document_element();
    if (std::string_view(root.name()) != "xrdMeasurements")
        throw IoError(where + " has the root element '" + std::string(root.name()) + "', not xrdMeasurements");
    const std::string_view space = root.attribute("xmlns").value();
    const std::string version = space.substr(0, kNamespace.size()) == kNamespace ? std::string(space.substr(kNamespace.size())) : "";
    const bool known = version.size() == 3 && version[1] == '.' &&
                       ((version[0] == '1' && version[2] >= '0' && version[2] <= '7') || (version[0] == '2' && version[2] >= '0' && version[2] <= '3'));
    if (!known)
        throw IoError(where + " is of version '" + (version.empty() ? std::string(space) : version) +
                      "', which is not read. Versions 1.0 to 1.7 and 2.0 to 2.3 are read.");
    const int major = version[0] - '0';
    InstrumentData file;
    file.header.format = "PANalytical XRDML version " + version;
    where = file_name + " (" + file.header.format + ")";
    const pugi::xml_node sample = root.child("sample");
    file.header.sample = sample.child_value("name");
    if (file.header.sample.empty()) file.header.sample = sample.child_value("id");
    std::size_t number = 0;
    for (const pugi::xml_node& measurement : root.children("xrdMeasurement")) {
        const std::string type = measurement.attribute("measurementType").value();
        if (type != "Scan" && type != "Repeated scan")
            throw IoError(detail::joined({where, " holds a measurement of type '", type,
                "', which is not a powder pattern. Only Scan and Repeated scan measurements are read."}));
        const pugi::xml_node beam = measurement.child("usedWavelength");
        const auto wavelength = [&](const char* line) {
            const pugi::xml_node node = beam.child(line);
            return node ? std::optional<double>(field_number(node.child_value(), where + " " + line)) : std::nullopt;
        };
        const std::optional<double> alpha1 = wavelength("kAlpha1");
        const std::optional<double> alpha2 = wavelength("kAlpha2");
        const std::optional<double> ratio = wavelength("ratioKAlpha2KAlpha1");
        for (const pugi::xml_node& scan : measurement.children("scan")) {
            InstrumentScan read = read_scan(scan, major, where + ": scan " + std::to_string(++number));
            set_wavelengths(read, alpha1.value_or(0.0), alpha2.value_or(0.0), ratio);
            if (file.scans.empty()) set_wavelengths(file.header, alpha1.value_or(0.0), alpha2.value_or(0.0), ratio);
            file.scans.push_back(std::move(read));
        }
    }
    if (file.scans.empty()) throw IoError(where + " holds no scan");
    return file;
}

}  // namespace edi::detail
