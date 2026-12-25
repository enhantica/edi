// SPDX-License-Identifier: BSD-3-Clause
#include "edi/data_source.hpp"

#include <array>
#include <bit>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

#include "edi/online_link.hpp"

namespace edi {
namespace {

// Hashes every column behind a mark that says which one it is and how many values it has, so moved values differ.
class ColumnHash {
   public:
    template <typename T>
    void column(const std::vector<T>& values) {
        number(static_cast<std::uint64_t>(values.size()));
        for (const T& value : values) add(value);
    }
    template <typename T>
    void column(const std::optional<std::vector<T>>& values) {
        flag(values.has_value());
        if (values) column(*values);
    }
    void flag(bool set) { number(static_cast<std::uint64_t>(set)); }
    std::string hex() {
        flush();
        return hash_.hex();
    }

   private:
    void add(double value) { number(std::bit_cast<std::uint64_t>(value)); }
    void add(std::int32_t value) { number(static_cast<std::uint64_t>(static_cast<std::int64_t>(value))); }
    void add(const std::string& value) {
        number(static_cast<std::uint64_t>(value.size()));
        buffer_ += value;
    }
    void add(const std::vector<std::string>& value) { column(value); }
    void number(std::uint64_t value) {
        for (unsigned shift = 0; shift < 64; shift += 8) buffer_ += static_cast<char>((value >> shift) & 0xffU);
        if (buffer_.size() >= kBlock) flush();
    }
    void flush() {
        hash_.update(buffer_);
        buffer_.clear();
    }

    static constexpr std::size_t kBlock = 1U << 16U;
    online::Sha256Stream hash_;
    std::string buffer_;
};

void add_loop(ColumnHash& hash, const std::optional<CarriedLoop>& loop) {
    hash.flag(loop.has_value());
    if (!loop) return;
    hash.column(loop->columns.get());
    hash.column(loop->rows.get());
}

}  // namespace

MeasuredColumns measured_columns(const ExperimentBase& experiment) {
    MeasuredColumns out{experiment.data, experiment.reflections, experiment.carried_reflections,
                        experiment.carried_calculation};
    if (out.data) out.data->clear_computed();
    if (out.reflections) out.reflections->clear_computed();
    return out;
}

BraggPdExperiment without_columns(const BraggPdExperiment& experiment) {
    BraggPdExperiment out(experiment);
    out.data.reset();
    out.reflections.reset();
    out.carried_reflections.reset();
    out.carried_calculation = false;
    out.refln = {};
    out.computed_source.reset();
    return out;
}

std::string columns_digest(const MeasuredColumns& columns) {
    ColumnHash hash;
    hash.flag(columns.data.has_value());
    if (columns.data) {
        hash.column(columns.data->two_theta.get());
        hash.column(columns.data->time_of_flight.get());
        hash.column(columns.data->intensity_meas.get());
        hash.column(columns.data->intensity_meas_su.get());
    }
    hash.flag(columns.reflections.has_value());
    if (columns.reflections) {
        hash.column(columns.reflections->index_h.get());
        hash.column(columns.reflections->index_k.get());
        hash.column(columns.reflections->index_l.get());
        hash.column(columns.reflections->intensity_meas.get());
        hash.column(columns.reflections->intensity_meas_su.get());
        hash.column(columns.reflections->wavelength.get());
    }
    // Not whether a calculation came with the file: a calculation clears that, the data stay the same.
    add_loop(hash, columns.carried_reflections);
    return hash.hex();
}

DataPlace data_place(const std::string& path, const MeasuredColumns& columns,
                     std::function<MeasuredColumns(const std::string& path)> read) {
    std::error_code unread;
    const std::uintmax_t bytes = std::filesystem::file_size(path, unread);
    if (unread) throw std::invalid_argument("cannot read " + path);
    return {path, static_cast<std::uint64_t>(bytes), online::file_sha256(path), columns_digest(columns), std::move(read)};
}

std::size_t DataSource::bytes() const noexcept {
    std::size_t out = sizeof(*this) + places.capacity() * sizeof(DataPlace);
    for (const DataPlace& place : places)
        out += place.path.capacity() + place.digest.capacity() + place.columns.capacity();
    return out;
}

std::string changed_file(const DataPlace& place) {
    std::error_code unread;
    const std::uintmax_t bytes = std::filesystem::file_size(place.path, unread);
    if (unread) return "the file is missing or cannot be read";
    if (bytes != place.bytes || online::file_sha256(place.path) != place.digest) return "the file has changed";
    return {};
}

MeasuredColumns read_again(const DataSource& source) {
    std::string reasons;
    for (const DataPlace& place : source.places) {
        std::string reason;
        try {
            reason = changed_file(place);
            if (reason.empty()) {
                MeasuredColumns columns = place.read(place.path);
                if (columns_digest(columns) == place.columns) return columns;
                reason = "the file no longer gives the same data";
            }
        } catch (const std::exception& refusal) {
            reason = refusal.what();
        }
        reasons += (reasons.empty() ? "" : "; ") + place.path + ": " + reason;
    }
    throw std::invalid_argument(reasons.empty() ? "no file is known for the data" : reasons);
}

}  // namespace edi
