// SPDX-License-Identifier: BSD-3-Clause
// Rigaku RAS text files and RASX archives. Rigaku publishes no specification: the keys are the ones GSAS-II, Profex and
// openreadout read, checked against real files. ADR-0141 says what is read and what is refused.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <regex>
#include <string>
#include <vector>

#include "cif_lexer.hpp"
#include "instrument_data_detail.hpp"

namespace edi::detail {
namespace {

// What a scan's header says about it, in a RAS header or a RASX conditions document.
struct Conditions {
    std::string axis, unit_x, unit_y, mode, speed_unit;
    std::optional<double> step, speed;
    std::optional<std::size_t> declared;
    std::map<std::string, std::string> angles;  // where ω, χ and φ stood
};

struct Row {
    double x = 0.0, y = 0.0, factor = 1.0;
    std::string x_text;
};

std::optional<double> optional_number(const std::string& text, const std::string& where) {
    if (text.find_first_not_of(" \t") == std::string::npos) return std::nullopt;
    return field_number(text, where);
}

// RAS files are Latin-1.
std::string utf8_of_latin1(std::string_view text) {
    std::string utf8;
    for (const char byte : text) {
        const auto c = static_cast<unsigned char>(byte);
        if (c < 0x80) {
            utf8 += static_cast<char>(c);
        } else {
            utf8 += static_cast<char>(0xC0 | (c >> 6));
            utf8 += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return utf8;
}

std::vector<std::string_view> fields_of(std::string_view line) {
    std::vector<std::string_view> fields;
    for (std::size_t from = line.find_first_not_of(" \t\r"); from != std::string_view::npos;) {
        const std::size_t to = line.find_first_of(" \t\r", from);
        fields.push_back(line.substr(from, to - from));
        from = to == std::string_view::npos ? to : line.find_first_not_of(" \t\r", to);
    }
    return fields;
}

void add_row(std::vector<Row>& rows, std::string_view line, const std::string& where) {
    const std::vector<std::string_view> fields = fields_of(line);
    if (fields.empty()) return;
    const std::string point = where + " point " + std::to_string(rows.size() + 1);
    if (fields.size() < 2 || fields.size() > 3) throw IoError(point + " has " + std::to_string(fields.size()) + " values, not 2 or 3");
    rows.push_back({field_number(fields[0], point), field_number(fields[1], point), fields.size() == 3 ? field_number(fields[2], point) : 1.0,
                    field_text(fields[0])});
}

InstrumentScan rigaku_scan(const Conditions& scan, const std::vector<Row>& rows, const std::string& where) {
    if (scan.axis != "TwoTheta" && scan.axis != "TwoThetaTheta" && scan.axis != "TwoThetaOmega")
        throw IoError(where + " is a '" + scan.axis +
                      "' scan, which does not move 2θ. Only TwoTheta, TwoThetaTheta and TwoThetaOmega scans are read.");
    if (scan.unit_x != "deg") throw IoError(where + " gives its positions in '" + scan.unit_x + "', not in degrees");
    if (rows.empty()) throw IoError(where + " holds no points");
    if (scan.declared && rows.size() != *scan.declared)
        throw IoError(where + " holds " + std::to_string(rows.size()) + " points of the " + std::to_string(*scan.declared) +
                      " it declares: it is truncated");
    // The time per point: the step over a speed in degrees per minute (a continuous scan, Rigaku's unit when none is
    // given), or the seconds per step.
    std::optional<double> time;
    const bool per_minute = scan.speed_unit == "deg/min" || (scan.speed_unit.empty() && scan.mode == "CONTINUOUS");
    if (scan.speed && *scan.speed > 0.0 && per_minute && scan.step && *scan.step > 0.0) time = *scan.step * 60.0 / *scan.speed;
    if (scan.speed && *scan.speed > 0.0 && scan.speed_unit == "sec") time = scan.speed;
    const bool cps = scan.unit_y == "cps";
    if (!cps && scan.unit_y != "counts") throw IoError(where + " gives its intensities in '" + scan.unit_y + "', not in counts or cps");
    if (cps && !time) throw IoError(where + " gives its intensities in cps without a scan speed and step to give their counting time");
    InstrumentScan read;
    read.counting_time = time;
    for (const Row& row : rows) {
        if (row.factor != 1.0)
            throw IoError(where + " has an attenuator factor of " + std::format("{:f}", row.factor) + " at 2θ = " + std::format("{:f}", row.x) +
                          ", which is not read. Only files with a factor of 1 at every point are read.");
        if (!(row.y >= 0.0)) throw IoError(where + " holds " + std::format("{:f}", row.y) + " at 2θ = " + std::format("{:f}", row.x) + ", which is not an intensity");
        // Files from a HyPix detector hold counts that are not whole, and no reader or note says how they relate to
        // the counts measured. √y is the usual estimate for them (GSAS-II takes the same), not a counting statistic.
        read.x.push_back(row.x);
        read.x_text.push_back(row.x_text);
        read.y.push_back(row.y);
        read.sigma.push_back(std::sqrt(cps ? row.y / *time : row.y));
    }
    return read;
}

// Scans of one 2θ range at different ω, χ or φ make a reciprocal-space map, not powder patterns.
void refuse_map(const std::vector<InstrumentScan>& scans, const std::vector<Conditions>& conditions, const std::string& where) {
    for (std::size_t i = 0; i < scans.size(); ++i)
        for (std::size_t j = i + 1; j < scans.size(); ++j) {
            const bool same_range = std::abs(scans[i].x.front() - scans[j].x.front()) < 1e-6 && std::abs(scans[i].x.back() - scans[j].x.back()) < 1e-6;
            if (same_range && conditions[i].angles != conditions[j].angles)
                throw IoError(where + " holds scans of the same 2θ range at different ω, χ or φ: a reciprocal-space map, not "
                              "powder patterns");
        }
}

// The lines the beam holds, by the file's wave type (RAS MEAS_COND_XG_WAVE_TYPE, RASX WaveType): Ka both, Ka1 or Kb
// that line alone. The files give no ratio, so a Kα beam takes the usual 0.5 (the Burger-Dorgelo rule, GSAS-II's
// default). A file that does not say is taken as Kα, the tube's beam without a monochromator. Another wave type
// presets nothing.
void take_wavelengths(InstrumentHeader& header, const std::string& wave_type, const std::string& alpha1, const std::string& alpha2,
                      const std::string& beta, const std::string& where) {
    const double first = optional_number(alpha1, where + " Kα1").value_or(0.0);
    if (wave_type == "Ka" || wave_type.empty())
        set_wavelengths(header, first, optional_number(alpha2, where + " Kα2").value_or(0.0), 0.5);
    if (wave_type == "Ka1") set_wavelengths(header, first, 0.0, 0.0);
    if (wave_type == "Kb") set_wavelengths(header, optional_number(beta, where + " Kβ").value_or(0.0), 0.0, 0.0);
}

// A header value, empty when the key is absent.
std::string value_of(const std::map<std::string, std::string>& header, const std::string& key) {
    const auto found = header.find(key);
    return found == header.end() ? std::string{} : found->second;
}

std::string unquoted(std::string_view value) {
    const auto start = value.find_first_not_of(" \t\r");
    if (start == std::string_view::npos) return {};
    value = value.substr(start, value.find_last_not_of(" \t\r") - start + 1);
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
    return std::string(value);
}

std::string_view without_bom(std::string_view text) { return text.substr(cif_lexer::utf8_bom_size(text)); }

}  // namespace

bool is_ras(std::string_view head) { return without_bom(head).substr(0, 15) == "*RAS_DATA_START"; }

bool is_rasx(Archive& archive) {
    for (const std::string& name : archive.members())
        if (name.substr(0, 4) == "Data" && name.find("/Profile") != std::string::npos && name.size() > 4 && name.substr(name.size() - 4) == ".txt")
            return true;
    return false;
}

InstrumentData read_ras(const std::string& bytes, const std::string& file_name) {
    const std::string where = file_name + " (Rigaku RAS)";
    const std::string_view text = without_bom(bytes);
    if (!is_ras(text)) throw IoError(where + " does not begin with *RAS_DATA_START");
    InstrumentData file;
    file.header.format = "Rigaku RAS";
    std::vector<Conditions> conditions;
    std::map<std::string, std::string> header;
    std::vector<Row> rows;
    enum { Outside, Header, Points } state = Outside;
    bool ended = false;
    for (std::size_t from = 0; from < text.size() && !ended;) {
        const std::size_t to = std::min(text.find('\n', from), text.size());
        const std::string_view line = text.substr(from, to - from);
        from = to + 1;
        const std::string scan_where = where + ": scan " + std::to_string(conditions.size() + 1);
        if (line.substr(0, 17) == "*RAS_HEADER_START") {
            header.clear();
            state = Header;
        } else if (line.substr(0, 15) == "*RAS_HEADER_END") {
            state = Outside;
        } else if (line.substr(0, 14) == "*RAS_INT_START") {
            rows.clear();
            state = Points;
        } else if (line.substr(0, 12) == "*RAS_INT_END") {
            Conditions scan;
            const auto key = [&](const char* name) { return value_of(header, name); };
            scan.axis = key("MEAS_SCAN_AXIS_X");
            scan.unit_x = key("MEAS_SCAN_UNIT_X");
            scan.unit_y = key("MEAS_SCAN_UNIT_Y");
            scan.mode = key("MEAS_SCAN_MODE");
            scan.speed_unit = key("MEAS_SCAN_SPEED_UNIT");
            scan.step = optional_number(key("MEAS_SCAN_STEP"), scan_where + " MEAS_SCAN_STEP");
            scan.speed = optional_number(key("MEAS_SCAN_SPEED"), scan_where + " MEAS_SCAN_SPEED");
            if (const auto count = optional_number(key("MEAS_DATA_COUNT"), scan_where + " MEAS_DATA_COUNT"))
                scan.declared = static_cast<std::size_t>(std::llround(*count));
            // MEAS_COND_AXIS_NAME-<n> names an axis and MEAS_COND_AXIS_POSITION-<n> holds where it stood. The
            // MEAS_COND_AXIS_NAME_INTERNAL-<n> keys beside them are not these.
            static const std::regex axis_name("MEAS_COND_AXIS_NAME-([0-9]+)");
            for (const auto& [name, value] : header) {
                std::smatch number;
                if (std::regex_match(name, number, axis_name) && (value == "Omega" || value == "Chi" || value == "Phi"))
                    scan.angles[value] = value_of(header, "MEAS_COND_AXIS_POSITION-" + number[1].str());
            }
            file.scans.push_back(rigaku_scan(scan, rows, scan_where));
            if (conditions.empty()) {
                file.header.sample = utf8_of_latin1(key("FILE_SAMPLE"));
                take_wavelengths(file.header, key("MEAS_COND_XG_WAVE_TYPE"), key("HW_XG_WAVE_LENGTH_ALPHA1"),
                                 key("HW_XG_WAVE_LENGTH_ALPHA2"), key("HW_XG_WAVE_LENGTH_BETA"), scan_where);
            }
            conditions.push_back(std::move(scan));
            state = Outside;
        } else if (line.substr(0, 13) == "*RAS_DATA_END") {
            ended = true;
        } else if (state == Header && !line.empty() && line.front() == '*') {
            const std::size_t blank = line.find_first_of(" \t");
            if (blank != std::string_view::npos) header[std::string(line.substr(1, blank - 1))] = unquoted(line.substr(blank));
        } else if (state == Points) {
            add_row(rows, line, scan_where);
        }
    }
    if (state == Points) throw IoError(where + " ends inside scan " + std::to_string(conditions.size() + 1) + "'s points: it is truncated");
    if (file.scans.empty()) throw IoError(where + " holds no scan");
    refuse_map(file.scans, conditions, where);
    return file;
}

InstrumentData read_rasx(const std::string& bytes, const std::string& file_name) {
    const std::string where = file_name + " (Rigaku RASX)";
    Archive archive(bytes);
    if (!archive.open()) throw IoError(where + " is not a zip archive that can be opened: it may be truncated");
    // Data<k> folders, in the order of k.
    std::vector<unsigned long> numbers;
    for (const std::string& name : archive.members()) {
        if (name.substr(0, 4) != "Data") continue;
        const std::size_t slash = name.find('/');
        const std::string digits = name.substr(4, slash == std::string::npos ? std::string::npos : slash - 4);
        if (digits.empty() || digits.size() > 6 || digits.find_first_not_of("0123456789") != std::string::npos) continue;
        numbers.push_back(std::stoul(digits));
    }
    std::sort(numbers.begin(), numbers.end());
    numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());
    if (numbers.empty()) throw IoError(where + " holds no Data folder with a profile");
    InstrumentData file;
    file.header.format = "Rigaku RASX";
    std::vector<Conditions> conditions;
    for (const unsigned long k : numbers) {
        const std::string folder = "Data" + std::to_string(k) + "/";
        const std::string profile = folder + "Profile" + std::to_string(k) + ".txt";
        const std::string conditions_name = folder + "MesurementConditions" + std::to_string(k) + ".xml";
        const std::string scan_where = where + " " + folder.substr(0, folder.size() - 1);
        for (const std::string& member : {profile, conditions_name})
            if (!archive.has(member)) throw IoError(std::string(where).append(" lacks ").append(member).append(": the archive is incomplete"));
        const pugi::xml_document document = parsed_xml(archive.member(conditions_name, where), scan_where + " conditions");
        const auto value = [&](const char* element) {
            const pugi::xml_node node = document.find_node([element](const pugi::xml_node& n) { return std::strcmp(n.name(), element) == 0; });
            return std::string(node.child_value());
        };
        const pugi::xml_node information = document.first_element_by_path("MeasurementConditions/ScanInformation");
        Conditions scan;
        scan.axis = information.child_value("AxisName");
        scan.unit_x = information.child_value("PositionUnit");
        scan.unit_y = information.child_value("IntensityUnit");
        scan.mode = information.child_value("Mode");
        scan.speed_unit = information.child_value("SpeedUnit");
        scan.step = optional_number(information.child_value("Step"), scan_where + " Step");
        scan.speed = optional_number(information.child_value("Speed"), scan_where + " Speed");
        for (const pugi::xml_node& axis : document.find_node([](const pugi::xml_node& n) { return std::strcmp(n.name(), "Axes") == 0; }).children("Axis")) {
            const std::string name = axis.attribute("Name").value();
            if (name == "Omega" || name == "Chi" || name == "Phi") scan.angles[name] = axis.attribute("Position").value();
        }
        std::vector<Row> rows;
        const std::string text = archive.member(profile, where);
        const std::string_view points = without_bom(text);
        for (std::size_t from = 0; from < points.size();) {
            const std::size_t to = std::min(points.find('\n', from), points.size());
            add_row(rows, points.substr(from, to - from), scan_where);
            from = to + 1;
        }
        file.scans.push_back(rigaku_scan(scan, rows, scan_where));
        if (conditions.empty()) {
            file.header.sample = value("SampleName");
            take_wavelengths(file.header, value("WaveType"), value("WavelengthKalpha1"), value("WavelengthKalpha2"),
                             value("WavelengthKbeta"), scan_where);
        }
        conditions.push_back(std::move(scan));
    }
    refuse_map(file.scans, conditions, where);
    return file;
}

}  // namespace edi::detail
