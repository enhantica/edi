// SPDX-License-Identifier: BSD-3-Clause
// Which maker's reader takes a diffractometer data file, and what the readers share. ADR-0141.
#include "edi/instrument_data.hpp"

#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>

#include "instrument_data_detail.hpp"
#include "number_token.hpp"
#include "whole_file.hpp"

namespace edi {
namespace detail {

std::string data_file_name(const std::string& path, const std::string& name) {
    return std::filesystem::path(name.empty() ? path : name).filename().string();
}

std::string data_file_bytes(const std::string& path, const std::string& where) {
    // A folder opens as a stream on some systems, so only a file is read.
    std::error_code error;
    std::optional<std::string> bytes;
    if (std::filesystem::is_regular_file(path, error)) bytes = whole_file(path);
    if (!bytes) throw IoError("cannot read data file '" + where + "'");
    return std::move(*bytes);
}

std::string data_file_head(std::istream& input, std::size_t count) {
    input.clear();
    input.seekg(0);
    std::string head(count, '\0');
    input.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(input.gcount()));
    return head;
}

std::string data_file_head(const std::string& path, std::size_t count) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    std::ifstream input(path, std::ios::binary);
    return data_file_head(input, count);
}

bool is_zip(std::string_view head) { return head.size() >= 4 && head.substr(0, 4) == std::string_view("PK\x03\x04", 4); }

pugi::xml_document parsed_xml(const std::string& text, const std::string& where) {
    pugi::xml_document document;
    const pugi::xml_parse_result result = document.load_buffer(text.data(), text.size());
    if (!result) throw IoError(where + " is not valid XML: " + result.description());
    return document;
}

std::string field_text(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start != std::string_view::npos) text = text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
    return std::string(text);
}

double field_number(std::string_view text, const std::string& where) {
    double value = 0.0;
    const std::string token = field_text(text);
    if (read_number(token, value) != NumberToken::ok) throw IoError(where + ": '" + token + "' is not a number");
    return value;
}

void take_counts(InstrumentScan& scan, double y, double x, const std::string& where) {
    if (!std::isfinite(y) || !std::isfinite(x)) throw IoError(where + ": a point is not a finite number");
    if (y < 0.0 || y != std::floor(y))
        throw IoError(where + " holds " + std::format("{:f}", y) + " at 2θ = " + std::format("{:f}", x) +
                      ", which is not a number of counts (processed data, such as a background-subtracted export). "
                      "Load the raw measurement, or export the pattern with its uncertainties as columns.");
    scan.x.push_back(x);
    scan.y.push_back(y);
    scan.sigma.push_back(std::sqrt(y));
}

void per_second(InstrumentScan& scan, const std::vector<double>& times) {
    if (times.empty()) return;
    const bool same =
        std::all_of(times.begin(), times.end(), [&](double t) { return std::abs(t - times.front()) <= 1e-9 * times.front(); });
    if (same) {
        scan.counting_time = times.front();
        return;
    }
    // Points counted for different times are compared per second.
    for (std::size_t i = 0; i < times.size(); ++i) {
        scan.y[i] /= times[i];
        scan.sigma[i] /= times[i];
    }
}

}  // namespace detail

std::string maker_name(DataMaker maker) {
    switch (maker) {
        case DataMaker::None:
            return {};
        case DataMaker::Gsas:
            return "GSAS";
        case DataMaker::Bruker:
            return "Bruker";
        case DataMaker::Stoe:
            return "STOE";
        case DataMaker::Panalytical:
            return "PANalytical";
        case DataMaker::Rigaku:
            return "Rigaku";
        case DataMaker::Ill:
            return "ILL";
        case DataMaker::Cif:
            return "CIF";
    }
    return {};
}

DataMaker instrument_data_maker(const std::string& path) {
    std::error_code error;
    std::ifstream file;
    if (std::filesystem::is_regular_file(path, error)) file.open(path, std::ios::binary);
    return instrument_data_maker(path, file);
}

DataMaker instrument_data_maker(const std::string& path, std::istream& file) {
    using namespace detail;
    const std::string head = data_file_head(file, 4096);
    const MeasuredFileType type = measured_file_type(path);
    if (bruker_raw_version(head) >= 0) return DataMaker::Bruker;
    if (is_stoe_raw(head)) return DataMaker::Stoe;
    // A file with a maker's own extension is that maker's even when it is damaged, so the refusal says what it lacks.
    if (type == MeasuredFileType::Panalytical || is_xrdml(head)) return DataMaker::Panalytical;
    if (type == MeasuredFileType::Rigaku || is_ras(head)) return DataMaker::Rigaku;
    if (is_zip(head)) {
        if (type == MeasuredFileType::Bruker) return DataMaker::Bruker;
        const std::string bytes = data_file_bytes(path, path);
        Archive archive(bytes);
        if (is_brml(archive)) return DataMaker::Bruker;
        if (is_rasx(archive)) return DataMaker::Rigaku;
        return DataMaker::None;
    }
    if (head.empty() || head.find('\0') != std::string::npos) return DataMaker::None;
    file.clear();
    file.seekg(0);
    if (ill_layout(file) != 0) return DataMaker::Ill;
    file.clear();
    file.seekg(0);
    return is_powder_cif(file) ? DataMaker::Cif : DataMaker::None;
}

InstrumentData read_instrument_data(const std::string& path, const std::string& name) {
    using namespace detail;
    const std::string where = data_file_name(path, name);
    const DataMaker maker = instrument_data_maker(path);
    if (maker == DataMaker::Ill) return read_ill(path, where);
    const std::string bytes = data_file_bytes(path, where);
    if (maker == DataMaker::Cif) return read_powder_cif(bytes, where);
    if (maker == DataMaker::Bruker) return read_bruker(bytes, where);
    if (maker == DataMaker::Stoe) return read_stoe_raw(bytes, where);
    if (maker == DataMaker::Panalytical) return read_xrdml(bytes, where);
    if (maker == DataMaker::Rigaku)
        return is_zip(bytes) ? read_rasx(bytes, where) : read_ras(bytes, where);
    throw IoError(where + " is not a diffractometer data file edi reads");
}

std::string unread_instrument_data(const std::string& path, const std::string& name) {
    const std::string head = detail::data_file_head(path, 256);
    if (!detail::is_stoe_raw_of_any_version(head) || detail::is_stoe_raw(head)) return {};
    return detail::data_file_name(path, name) + " is a STOE RAW file of version '" +
           detail::Bytes(head, path).text(0, 14, path) + "', which is not read. Files of version RAW_1.06Powdat are read.";
}

}  // namespace edi
