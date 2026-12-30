// SPDX-License-Identifier: BSD-3-Clause
// What the readers of diffractometer data files share (ADR-0141): the file's bytes, binary fields, zip archives, XML and
// the counts rule. Each maker's reader is declared at the end.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/instrument_data.hpp"
#include "edi/io.hpp"
#include "miniz.h"
#include "pugixml.hpp"

namespace edi::detail {

std::string data_file_name(const std::string& path, const std::string& name);
// The whole file, or an IoError naming `where`.
std::string data_file_bytes(const std::string& path, const std::string& where);
// At most `count` bytes from the start of the file, empty when it cannot be read.
std::string data_file_head(const std::string& path, std::size_t count);

// The bytes of a binary file, read little-endian. Every read past the end says the file is truncated.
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
    std::uint8_t u8(std::size_t offset, const std::string& what) const { return at<std::uint8_t>(offset, what); }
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

// A zip archive held in memory, as BRML and RASX files are.
class Archive {
   public:
    explicit Archive(const std::string& bytes) { open_ = mz_zip_reader_init_mem(&zip_, bytes.data(), bytes.size(), 0) != 0; }
    ~Archive() {
        if (open_) mz_zip_reader_end(&zip_);
    }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    bool open() const { return open_; }
    bool has(const std::string& member) { return open_ && mz_zip_reader_locate_file(&zip_, member.c_str(), nullptr, 0) >= 0; }
    std::vector<std::string> members() {
        std::vector<std::string> names;
        for (mz_uint i = 0; open_ && i < mz_zip_reader_get_num_files(&zip_); ++i) {
            std::array<char, 512> name{};
            mz_zip_reader_get_filename(&zip_, i, name.data(), static_cast<mz_uint>(name.size()));
            names.emplace_back(name.data());
        }
        return names;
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

bool is_zip(std::string_view head);
pugi::xml_document parsed_xml(const std::string& text, const std::string& where);
// A number written in an XML or text field, blanks around it allowed.
// The field without the whitespace around it.
std::string field_text(std::string_view text);
double field_number(std::string_view text, const std::string& where);
// Kα1, and Kα2 with its ratio; a ratio of 0 or no Kα2 says the beam has one wavelength.
// For the file's header or for one scan.
template <typename Beam>
void set_wavelengths(Beam& beam, double alpha1, double alpha2, std::optional<double> ratio) {
    if (alpha1 > 0.0) beam.wavelength = alpha1;
    if (!ratio) return;
    if (alpha2 > 0.0 && *ratio > 0.0) {
        beam.wavelength_2 = alpha2;
        beam.wavelength_2_to_1_ratio = ratio;
    } else {
        beam.wavelength_2_to_1_ratio = 0.0;
    }
}
// Counts per point, which are whole numbers, so that their uncertainty is their square root.
void take_counts(InstrumentScan& scan, double y, double x, const std::string& where);
// Divides the intensities and uncertainties by each point's counting time when the times differ, or keeps the one time.
void per_second(InstrumentScan& scan, const std::vector<double>& times);

// The readers, each given the file's bytes and its name for the texts.
int bruker_raw_version(std::string_view head);
bool is_brml(Archive& archive);
InstrumentData read_bruker(const std::string& bytes, const std::string& file_name);
bool is_stoe_raw(std::string_view head);
bool is_stoe_raw_of_any_version(std::string_view head);
InstrumentData read_stoe_raw(const std::string& bytes, const std::string& file_name);
bool is_xrdml(std::string_view head);
InstrumentData read_xrdml(const std::string& bytes, const std::string& file_name);
bool is_ras(std::string_view head);
bool is_rasx(Archive& archive);
InstrumentData read_ras(const std::string& bytes, const std::string& file_name);
InstrumentData read_rasx(const std::string& bytes, const std::string& file_name);
// ILL text files, by FullProf's Ins number (3, 5 or 6), 0 for none (fullprof_data.cpp).
int ill_layout(std::istream& file);
int ill_layout(const std::string& path);
// FullProf's Ins=0: a first line of start, step and end, then the intensities.
bool is_fullprof_steps(std::istream& file);
// An ILL layout, or else Ins=0.
InstrumentData read_fullprof(const std::string& path, const std::string& file_name);
// A powder CIF that a reader of plain columns would not get right (cif_data.cpp).
bool is_powder_cif(std::istream& file);
InstrumentData read_powder_cif(const std::string& bytes, const std::string& file_name);

}  // namespace edi::detail
