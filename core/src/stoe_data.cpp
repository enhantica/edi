// SPDX-License-Identifier: BSD-3-Clause
// STOE RAW files of version 1.06 holding one range. STOE publishes no specification: the offsets are the ones Profex and
// xrdpattern read, checked against a real file. ADR-0141 says what is read and what is refused.
#include <cmath>
#include <format>
#include <string>

#include "instrument_data_detail.hpp"

namespace edi::detail {
namespace {

constexpr std::string_view kMagic = "RAW_1.06Powdat";
constexpr std::size_t kRange = 2048;  // where the range's header starts
constexpr std::size_t kBlock = 512;

}  // namespace

bool is_stoe_raw(std::string_view head) { return head.substr(0, kMagic.size()) == kMagic && is_stoe_raw_of_any_version(head); }

bool is_stoe_raw_of_any_version(std::string_view head) {
    // Bruker's magics have no underscore after RAW, and the header holds zero bytes, which a text file never does.
    return head.size() >= 8 && head.substr(0, 4) == "RAW_" && head.find('\0') != std::string_view::npos;
}

InstrumentData read_stoe_raw(const std::string& bytes, const std::string& file_name) {
    const Bytes raw(bytes, file_name + " (STOE RAW version 1.06)");
    const std::string& where = raw.where();
    const std::size_t blocks = raw.u8(496, where + "'s header");
    const std::size_t points = raw.u16(kRange + 34, where + "'s range header");
    const double start = raw.f32(kRange + 44, where + "'s range header");
    const double end = raw.f32(kRange + 52, where + "'s range header");
    const double step = raw.f32(kRange + 60, where + "'s range header");
    if (points == 0 || !(step > 0.0)) throw IoError(where + " holds a range of no points or with a step that is not positive");
    // The end is written to float precision.
    const double last = start + static_cast<double>(points - 1) * step;
    if (std::abs(last - end) > 1e-3 * step + 1e-5 * std::abs(end))
        throw IoError(where + " says its range ends at " + std::format("{:f}", end) + ", but " + std::to_string(points) +
                      " points from " + std::format("{:f}", start) + " in steps of " + std::format("{:f}", step) + " end at " +
                      std::format("{:f}", last) + ": its header cannot be read");
    // The range's points take `blocks` blocks of 512 bytes after its header (the real file's count leaves the header
    // out): 4-byte integers when they fill them that way, 2-byte otherwise.
    if (blocks * kBlock < 2 * points)
        throw IoError(where + " gives its range " + std::to_string(blocks) + " blocks of 512 bytes, too few for its " +
                      std::to_string(points) + " points");
    const std::size_t width = blocks * kBlock / points >= 4 ? 4 : 2;
    const std::size_t data = kRange + kBlock;
    raw.need(data, points * width, where + "'s points");
    if (!raw.only_zeros_from(std::min(raw.size(), std::max(data + blocks * kBlock, data + points * width))))
        throw IoError(where + " holds more than one range, and only files of one range are read");
    InstrumentData file;
    file.header.format = "STOE RAW version 1.06";
    InstrumentScan scan;
    for (std::size_t i = 0; i < points; ++i) {
        const double y = width == 4 ? static_cast<double>(raw.at<std::int32_t>(data + i * 4, where))
                                    : static_cast<double>(raw.u16(data + i * 2, where));
        take_counts(scan, y, start + static_cast<double>(i) * step, where);
    }
    file.scans.push_back(std::move(scan));
    return file;
}

}  // namespace edi::detail
