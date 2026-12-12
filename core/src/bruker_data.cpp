// SPDX-License-Identifier: BSD-3-Clause
// Bruker RAW (versions 1 to 4) and BRML measured data files. Bruker publishes no specification: the offsets are the ones
// xylib, GSAS-II, geddes and openreadout read, checked against real files. Which layouts are read, and what their x and
// intensities mean, is ADR-0138.
#include "edi/bruker_data.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <utility>

#include "edi/io.hpp"
#include "miniz.h"
#include "pugixml.hpp"
#include "whole_file.hpp"

namespace edi {
namespace {

std::string file_name_of(const std::string& path, const std::string& name) {
    return std::filesystem::path(name.empty() ? path : name).filename().string();
}

std::string whole_file(const std::string& path, const std::string& where) {
    // A folder opens as a stream on some systems, so only a file is read.
    std::error_code error;
    std::optional<std::string> bytes;
    if (std::filesystem::is_regular_file(path, error)) bytes = detail::whole_file(path);
    if (!bytes) throw IoError("cannot read data file '" + where + "'");
    return std::move(*bytes);
}

// The bytes of a binary RAW file, read little-endian. Every read past the end says the range is truncated.
class Bytes {
   public:
    Bytes(std::string_view bytes, std::string where) : bytes_(bytes), where_(std::move(where)) {}
    std::size_t size() const { return bytes_.size(); }
    void need(std::size_t at, std::size_t count, const std::string& what) const {
        if (at > bytes_.size() || count > bytes_.size() - at)
            throw IoError(what + " runs past the end of the file, at byte " + std::to_string(bytes_.size()) + ": it is truncated");
    }
    template <typename T>
    T at(std::size_t offset, const std::string& what) const {
        need(offset, sizeof(T), what);
        std::array<unsigned char, sizeof(T)> raw{};
        std::memcpy(raw.data(), bytes_.data() + offset, sizeof(T));
        if constexpr (std::endian::native == std::endian::big) std::reverse(raw.begin(), raw.end());
        T value{};
        std::memcpy(&value, raw.data(), sizeof(T));
        return value;
    }
    std::uint32_t u32(std::size_t offset, const std::string& what) const { return at<std::uint32_t>(offset, what); }
    std::uint16_t u16(std::size_t offset, const std::string& what) const { return at<std::uint16_t>(offset, what); }
    double f32(std::size_t offset, const std::string& what) const { return static_cast<double>(at<float>(offset, what)); }
    double f64(std::size_t offset, const std::string& what) const { return at<double>(offset, what); }
    // Text of at most `count` bytes, ending at its first zero byte, without blanks at its ends.
    std::string text(std::size_t offset, std::size_t count, const std::string& what) const {
        need(offset, count, what);
        std::string_view text = bytes_.substr(offset, count);
        text = text.substr(0, std::min(text.find('\0'), text.size()));
        const auto start = text.find_first_not_of(" \t\r\n");
        if (start == std::string_view::npos) return {};
        return std::string(text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1));
    }
    bool only_zeros_from(std::size_t offset) const {
        return offset <= bytes_.size() && bytes_.find_first_not_of('\0', offset) == std::string_view::npos;
    }
    const std::string& where() const { return where_; }

   private:
    std::string_view bytes_;
    std::string where_;
};

std::string range_name(const Bytes& bytes, std::size_t index) { return bytes.where() + ": range " + std::to_string(index + 1); }

// Counts per point, as RAW files hold them: whole numbers, so that their uncertainty is their square root.
void take_counts(BrukerScan& scan, double y, double x, const std::string& where) {
    if (!std::isfinite(y) || !std::isfinite(x)) throw IoError(where + ": a point is not a finite number");
    if (y < 0.0 || y != std::floor(y))
        throw IoError(where + " holds " + std::to_string(y) + " at 2θ = " + std::to_string(x) +
                      ", which is not a number of counts (processed data, such as a background-subtracted export). "
                      "Load the raw measurement, or export the pattern with its uncertainties as columns.");
    scan.x.push_back(x);
    scan.y.push_back(y);
    scan.sigma.push_back(std::sqrt(y));
}

void constant_step(BrukerScan& scan, const Bytes& bytes, std::size_t data, std::size_t points, std::size_t record, double start,
                   double step, const std::string& where) {
    bytes.need(data, points * record, where + "'s points");
    for (std::size_t i = 0; i < points; ++i)
        take_counts(scan, bytes.f32(data + i * record, where), start + static_cast<double>(i) * step, where);
}

void set_wavelengths(BrukerHeader& header, double alpha1, double alpha2, std::optional<double> ratio) {
    if (alpha1 > 0.0) header.wavelength = alpha1;
    if (!ratio) return;
    if (alpha2 > 0.0 && *ratio > 0.0) {
        header.wavelength_2 = alpha2;
        header.wavelength_2_to_1_ratio = *ratio;
    } else {
        header.wavelength_2_to_1_ratio = 0.0;
    }
}

BrukerData read_raw_1(const Bytes& bytes) {
    BrukerData file;
    file.header.format = "Bruker RAW version 1";
    std::size_t at = 4;
    for (std::size_t index = 0;; ++index) {
        const std::string where = range_name(bytes, index);
        std::uint32_t points = bytes.u32(at, where);
        // Older writers repeat the magic before each further range.
        if (index > 0 && points == 0x20574152U) {  // "RAW " read as a number
            at += 4;
            points = bytes.u32(at, where);
        }
        BrukerScan scan;
        scan.counting_time = bytes.f32(at + 4, where);
        const double step = bytes.f32(at + 8, where);
        const double start = bytes.f32(at + 20, where);
        if (index == 0) {
            file.header.sample = bytes.text(at + 36, 32, where);
            // A version 1 file gives both lines but not their ratio.
            const double alpha1 = bytes.f32(at + 68, where);
            if (alpha1 > 0.0) file.header.wavelength = alpha1;
        }
        const std::uint32_t more = bytes.u32(at + 148, where);
        const std::size_t data = at + 152;
        constant_step(scan, bytes, data, points, 4, start, step, where);
        file.scans.push_back(std::move(scan));
        at = data + std::size_t{points} * 4;
        if (more == 0) break;
    }
    return file;
}

BrukerData read_raw_2(const Bytes& bytes) {
    BrukerData file;
    file.header.format = "Bruker RAW version 2";
    const std::string where = bytes.where();
    const std::uint16_t ranges = bytes.u16(4, where + "'s header");
    set_wavelengths(file.header, bytes.f32(190, where + "'s header"), bytes.f32(194, where + "'s header"),
                    bytes.f32(198, where + "'s header"));
    std::size_t at = 256;
    for (std::size_t index = 0; index < ranges; ++index) {
        const std::string range = range_name(bytes, index);
        const std::uint16_t header = bytes.u16(at, range);
        if (header < 48) throw IoError(range + " has a header of " + std::to_string(header) + " bytes, shorter than 48");
        const std::uint16_t points = bytes.u16(at + 2, range);
        BrukerScan scan;
        scan.counting_time = bytes.f32(at + 8, range);
        const double step = bytes.f32(at + 12, range);
        const double start = bytes.f32(at + 16, range);
        // 0 and 65535 mean no temperature.
        if (const std::uint16_t kelvin = bytes.u16(at + 46, range); kelvin != 0 && kelvin != 0xFFFF) scan.temperature = kelvin;
        constant_step(scan, bytes, at + header, points, 4, start, step, range);
        file.scans.push_back(std::move(scan));
        at += header + std::size_t{points} * 4;
    }
    return file;
}

BrukerData read_raw_3(const Bytes& bytes) {
    BrukerData file;
    file.header.format = "Bruker RAW version 3";
    const std::string where = bytes.where() + "'s header";
    const std::uint32_t ranges = bytes.u32(12, where);
    file.header.sample = bytes.text(326, 60, where);
    set_wavelengths(file.header, bytes.f64(624, where), bytes.f64(632, where), bytes.f64(648, where));
    std::size_t at = 712;
    for (std::size_t index = 0; index < ranges; ++index) {
        const std::string range = range_name(bytes, index);
        const std::uint32_t header = bytes.u32(at, range);
        if (header < 260) throw IoError(range + " has a header of " + std::to_string(header) + " bytes, shorter than 260");
        bytes.need(at, header, range + "'s header");
        const std::uint32_t points = bytes.u32(at + 4, range);
        const double start = bytes.f64(at + 16, range);
        const double step = bytes.f64(at + 176, range);
        const std::uint32_t scan_type = bytes.u32(at + 196, range);
        if (scan_type > 2)
            throw IoError(range + " is a scan of type " + std::to_string(scan_type) +
                          ", which does not move 2θ. Only coupled and detector scans are read.");
        const std::uint32_t varying = bytes.u32(at + 248, range);
        const std::uint32_t record = bytes.u32(at + 252, range);
        const std::uint32_t supplementary = bytes.u32(at + 256, range);
        if ((varying & ~1U) != 0)
            throw IoError(range + " records values other than 2θ at each point, which are not read");
        if (record != (varying == 0 ? 4U : 12U))
            throw IoError(range + " has records of " + std::to_string(record) + " bytes, which its layout does not explain");
        BrukerScan scan;
        scan.counting_time = bytes.f32(at + 192, range);
        if (const double kelvin = bytes.f32(at + 212, range); kelvin > 0.0) scan.temperature = kelvin;
        const std::size_t data = at + header + supplementary;
        if (varying == 0) {
            constant_step(scan, bytes, data, points, record, start, step, range);
        } else {
            // Each record holds the 2θ measured at the point after its counts.
            bytes.need(data, std::size_t{points} * record, range + "'s points");
            for (std::size_t i = 0; i < points; ++i)
                take_counts(scan, bytes.f32(data + i * record, range), bytes.f64(data + i * record + 4, range), range);
        }
        file.scans.push_back(std::move(scan));
        at = data + std::size_t{points} * record;
    }
    return file;
}

BrukerData read_raw_4(const Bytes& bytes) {
    BrukerData file;
    file.header.format = "Bruker RAW version 4";
    std::size_t at = 61;
    std::size_t index = 0;
    while (at < bytes.size()) {
        // Zero bytes can pad the end of the file.
        if (bytes.only_zeros_from(at)) break;
        const std::string where = bytes.where() + " at byte " + std::to_string(at);
        const std::uint32_t kind = bytes.u32(at, where);
        if (kind != 0 && kind != 160) {
            const std::uint32_t length = bytes.u32(at + 4, where);
            if (length < 8) throw IoError(where + ": a record of " + std::to_string(length) + " bytes, shorter than 8");
            bytes.need(at, length, where);
            if (kind == 10 && length >= 36 && bytes.text(at + 12, 24, where) == "SAMPLEID")
                file.header.sample = bytes.text(at + 36, length - 36, where);
            if (kind == 30 && length >= 120)
                set_wavelengths(file.header, bytes.f64(at + 80, where), bytes.f64(at + 88, where), bytes.f64(at + 104, where));
            at += length;
            continue;
        }
        const std::string range = range_name(bytes, index++);
        bytes.need(at, 160, range + "'s header");
        const std::string scan_type = bytes.text(at + 32, 24, range);
        if (scan_type != "Locked Coupled" && scan_type != "Unlocked Coupled" && scan_type != "Detector Scan")
            throw IoError(range + " is a '" + scan_type +
                          "' scan, which does not move 2θ. Only coupled and detector scans are read.");
        const double start = bytes.f64(at + 72, range);
        const double step = bytes.f64(at + 80, range);
        const std::uint32_t points = bytes.u32(at + 88, range);
        const std::uint32_t record = bytes.u32(at + 136, range);
        const std::uint32_t drives = bytes.u32(at + 140, range);
        if (record != 4)
            throw IoError(range + " has records of " + std::to_string(record) +
                          " bytes. Only records of 4 bytes, the counts at each point, are read.");
        BrukerScan scan;
        scan.counting_time = bytes.f32(at + 92, range);
        const std::size_t data = at + 160 + drives;
        constant_step(scan, bytes, data, points, record, start, step, range);
        file.scans.push_back(std::move(scan));
        at = data + std::size_t{points} * record;
    }
    if (file.scans.empty()) throw IoError(bytes.where() + " holds no range");
    return file;
}

// Which RAW version the magic names: 1 to 4, 0 for a RAW file of another version, -1 for no RAW file.
int raw_version(std::string_view head) {
    // The header of every version holds zero bytes, which a text file never does: a GSAS file can be titled "RAW ...".
    if (head.size() < 8 || head.substr(0, 3) != "RAW" || head.find('\0') == std::string_view::npos) return -1;
    if (head.substr(0, 4) == "RAW ") return 1;
    if (head.substr(0, 4) == "RAW2") return 2;
    if (head.substr(0, 7) == "RAW1.01") return 3;
    if (head.substr(0, 7) == "RAW4.00") return 4;
    return head[3] >= '0' && head[3] <= '9' ? 0 : -1;
}

// ----- BRML: a zip archive of XML documents.

class Archive {
   public:
    explicit Archive(const std::string& bytes) {
        open_ = mz_zip_reader_init_mem(&zip_, bytes.data(), bytes.size(), 0) != 0;
    }
    ~Archive() {
        if (open_) mz_zip_reader_end(&zip_);
    }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    bool open() const { return open_; }
    bool has(const std::string& member) {
        return open_ && mz_zip_reader_locate_file(&zip_, member.c_str(), nullptr, 0) >= 0;
    }
    std::string member(const std::string& name, const std::string& where) {
        const int index = mz_zip_reader_locate_file(&zip_, name.c_str(), nullptr, 0);
        std::size_t size = 0;
        void* data = index < 0 ? nullptr : mz_zip_reader_extract_to_heap(&zip_, static_cast<mz_uint>(index), &size, 0);
        if (data == nullptr) throw IoError(where + ": its member " + name + " cannot be read");
        std::string text(static_cast<const char*>(data), size);
        mz_free(data);
        return text;
    }

   private:
    mz_zip_archive zip_{};
    bool open_ = false;
};

constexpr const char* kDataContainer = "Experiment0/DataContainer.xml";

pugi::xml_document parsed(const std::string& text, const std::string& where) {
    pugi::xml_document document;
    const pugi::xml_parse_result result = document.load_buffer(text.data(), text.size());
    if (!result) throw IoError(where + " is not valid XML: " + result.description());
    return document;
}

double xml_number(std::string_view text, const std::string& where) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start != std::string_view::npos) text = text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
    double value = 0.0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(value))
        throw IoError(where + ": '" + std::string(text) + "' is not a number");
    return value;
}

std::optional<double> attribute_value(const pugi::xml_node& root, const char* element, const std::string& where) {
    const pugi::xml_node node = root.find_node([element](const pugi::xml_node& n) { return std::strcmp(n.name(), element) == 0; });
    if (!node || !node.attribute("Value")) return std::nullopt;
    return xml_number(node.attribute("Value").value(), where + " " + element);
}

// The columns of one scan's Datum rows, from its data views.
struct Columns {
    std::optional<std::size_t> time, factor, two_theta, counts;
};

Columns columns_of(const pugi::xml_node& route, const std::string& where) {
    Columns columns;
    std::size_t counters = 0;
    for (const pugi::xml_node& view : route.child("DataViews").children("RawDataView")) {
        const std::string type = view.attribute("xsi:type").value();
        const std::size_t start = view.attribute("Start").as_uint();
        const std::string logic = view.attribute("LogicName").value();
        if (type == "FixedRawDataView" && logic == "MeasuredTime") columns.time = start;
        if (type == "FixedRawDataView" && logic == "AbsorptionFactor") columns.factor = start;
        if (type == "VaryingRawDataView") {
            std::size_t field = 0;
            for (const pugi::xml_node& definition : view.child("Varying").children("FieldDefinitions")) {
                if (std::string(definition.attribute("FieldName").value()) == "TwoTheta") columns.two_theta = start + field;
                ++field;
            }
        }
        if (type == "RecordedRawDataView") {
            const pugi::xml_node recording = view.child("Recording");
            const unsigned width = recording.child("Size").child("X").text().as_uint(1);
            const unsigned height = recording.child("Size").child("Y").text().as_uint(1);
            if (width != 1 || height != 1)
                throw IoError(where + " records " + std::to_string(width) + " × " + std::to_string(height) +
                              " detector channels at each point (a detector frame), which are not read as a pattern");
            if (std::string(recording.child("Unit").attribute("Base").value()) != "Counts") continue;
            ++counters;
            columns.counts = start;
        }
    }
    if (counters > 1) throw IoError(where + " holds " + std::to_string(counters) + " counters, and does not say which is the pattern");
    if (!columns.counts) throw IoError(where + " holds no counts");
    return columns;
}

BrukerScan read_brml_scan(const pugi::xml_document& document, const std::string& where) {
    const pugi::xml_node routes = document.child("RawData").child("DataRoutes");
    pugi::xml_node route;
    std::size_t measured = 0;
    for (const pugi::xml_node& each : routes.children("DataRoute"))
        if (std::string(each.attribute("RouteFlag").value()) == "Measured") {
            route = each;
            ++measured;
        }
    if (measured != 1)
        throw IoError(where + " holds " + std::to_string(measured) + " measured data routes, and one is read");
    const pugi::xml_node information = route.child("ScanInformation");
    const Columns columns = columns_of(route, where);
    if (!columns.two_theta)
        throw IoError(where + " is a '" + std::string(information.attribute("VisibleName").value()) +
                      "' scan, which does not move 2θ. Only scans with a 2θ position at each point are read.");
    const double declared = xml_number(information.child_value("MeasurementPoints"), where + " MeasurementPoints");
    BrukerScan scan;
    std::vector<double> times;
    for (const pugi::xml_node& datum : route.children("Datum")) {
        std::vector<std::string_view> fields;
        const std::string_view row = datum.child_value();
        for (std::size_t from = 0;;) {
            const std::size_t comma = row.find(',', from);
            fields.push_back(row.substr(from, comma == std::string_view::npos ? std::string_view::npos : comma - from));
            if (comma == std::string_view::npos) break;
            from = comma + 1;
        }
        const std::string point = where + " point " + std::to_string(scan.x.size() + 1);
        const auto field = [&](std::size_t column) {
            if (column >= fields.size()) throw IoError(point + " has " + std::to_string(fields.size()) + " values, too few");
            return xml_number(fields[column], point);
        };
        // Without a counting time the values stay counts.
        const double time = columns.time ? field(*columns.time) : 1.0;
        const double factor = columns.factor ? field(*columns.factor) : 1.0;
        const double x = field(*columns.two_theta);
        const double y = field(*columns.counts);
        if (time <= 0.0 || factor <= 0.0) throw IoError(point + " has a counting time or absorber factor that is not positive");
        // The stored value is the counts times the absorber factor; the counts are whole within the value's rounding.
        const double counts = y / factor;
        if (counts < 0.0 || std::abs(counts - std::round(counts)) > 0.05)
            throw IoError(where + " holds " + std::string(fields[*columns.counts]) + " at 2θ = " + std::to_string(x) +
                          ", which is not a number of counts times its absorber factor");
        scan.x.push_back(x);
        scan.y.push_back(y);
        scan.sigma.push_back(factor * std::sqrt(std::round(counts)));
        if (columns.time) times.push_back(time);
    }
    if (static_cast<double>(scan.x.size()) != declared)
        throw IoError(where + " holds " + std::to_string(scan.x.size()) + " points of the " +
                      std::to_string(static_cast<long long>(declared)) + " it declares: it is truncated");
    if (times.empty()) return scan;
    const bool same = std::all_of(times.begin(), times.end(), [&](double t) { return std::abs(t - times.front()) <= 1e-9 * times.front(); });
    if (same) {
        scan.counting_time = times.front();
        return scan;
    }
    // Points counted for different times are compared per second.
    for (std::size_t i = 0; i < times.size(); ++i) {
        scan.y[i] /= times[i];
        scan.sigma[i] /= times[i];
    }
    return scan;
}

BrukerData read_brml(const std::string& bytes, const std::string& file_name) {
    const std::string where = file_name + " (Bruker BRML)";
    Archive archive(bytes);
    if (!archive.open()) throw IoError(where + " is not a zip archive");
    if (!archive.has(kDataContainer)) throw IoError(where + " has no " + std::string(kDataContainer) + ": it is not a BRML file");
    const pugi::xml_document container = parsed(archive.member(kDataContainer, where), where + " " + kDataContainer);
    std::vector<std::string> members;
    for (const pugi::xml_node& reference : container.child("DataContainer").child("RawDataReferenceList").children("string")) {
        std::string member = reference.child_value();
        std::replace(member.begin(), member.end(), '\\', '/');
        members.push_back(member);
    }
    if (members.empty()) throw IoError(where + "'s " + kDataContainer + " lists no measured data");
    BrukerData file;
    file.header.format = "Bruker BRML";
    for (const std::string& member : members) {
        if (!archive.has(member))
            throw IoError(where + " lacks " + member + ", which its " + kDataContainer + " lists: the archive is incomplete");
        const std::string scan_where = where + " " + member;
        const pugi::xml_document document = parsed(archive.member(member, where), scan_where);
        file.scans.push_back(read_brml_scan(document, scan_where));
        if (file.scans.size() > 1) continue;
        const pugi::xml_node raw = document.child("RawData");
        const std::optional<double> alpha1 = attribute_value(raw, "WaveLengthAlpha1", scan_where);
        const std::optional<double> alpha2 = attribute_value(raw, "WaveLengthAlpha2", scan_where);
        const std::optional<double> ratio = attribute_value(raw, "WaveLengthRatio", scan_where);
        set_wavelengths(file.header, alpha1.value_or(0.0), alpha2.value_or(0.0), ratio);
        const pugi::xml_node sample = raw.find_node([](const pugi::xml_node& n) {
            return std::strcmp(n.name(), "InfoItem") == 0 && std::strcmp(n.attribute("Name").value(), "SampleName") == 0;
        });
        if (sample) file.header.sample = sample.attribute("Value").value();
    }
    return file;
}

bool is_zip(std::string_view head) { return head.size() >= 4 && head.substr(0, 4) == std::string_view("PK\x03\x04", 4); }

}  // namespace

bool is_bruker_data_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    std::string head(256, '\0');
    input.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(input.gcount()));
    if (raw_version(head) >= 0) return true;
    if (!is_zip(head)) return false;
    // A .brml archive is read as one even without its data container, so the refusal says what is missing.
    if (measured_file_type(path) == MeasuredFileType::Bruker) return true;
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return false;
    const std::string bytes = whole_file(path, path);
    Archive archive(bytes);
    return archive.has(kDataContainer);
}

BrukerData read_bruker_data(const std::string& path, const std::string& name) {
    const std::string where = file_name_of(path, name);
    const std::string bytes = whole_file(path, where);
    if (is_zip(bytes)) return read_brml(bytes, where);
    // Every refusal names the format and version as well as the file.
    const int version = raw_version(std::string_view(bytes).substr(0, std::min<std::size_t>(bytes.size(), 256)));
    const Bytes raw(bytes, version > 0 ? where + " (Bruker RAW version " + std::to_string(version) + ")" : where);
    switch (version) {
        case 1:
            return read_raw_1(raw);
        case 2:
            return read_raw_2(raw);
        case 3:
            return read_raw_3(raw);
        case 4:
            return read_raw_4(raw);
        case 0:
            throw IoError(where + " is a Bruker RAW file of version '" + raw.text(0, 7, where) +
                          "', which is not read. Versions 1 to 4 are read (RAW, RAW2, RAW1.01 and RAW4.00).");
        default:
            throw IoError(where + " is not a Bruker RAW or BRML file");
    }
}

}  // namespace edi
