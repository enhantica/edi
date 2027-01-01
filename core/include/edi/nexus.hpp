// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/hdf5_blocks.hpp"

/// NeXus and HDF5 measured data (ADR-0130): the generic NeXus reading of one powder pattern or a
/// series of them, on the one thread that makes every libhdf5 call. A build without HDF5 reads
/// none and says so.
namespace edi::nexus {

/// Whether this build reads HDF5 files.
bool available();

/// Whether `path` names an HDF5 file by its extension: `.nxs`, `.nx5`, `.h5`, `.hdf5` or `.hdf`,
/// any case.
bool has_hdf5_extension(std::string_view path);

/// The one thread that makes every libhdf5 call. `run` queues a job there and waits for its result
/// or exception; called on that thread, it runs the job at once.
class Worker {
   public:
    static Worker& instance();
    template <class Job>
    auto run(Job job) -> decltype(job()) {
        if (on_worker()) return job();
        auto task = std::make_shared<std::packaged_task<decltype(job())()>>(std::move(job));
        auto result = task->get_future();
        // A read pinned to one registration of a served file stays pinned on the worker.
        post([task, pin = pinned_serving()]() mutable {
            const ServingScope scope(std::move(pin));
            (*task)();
        });
        return result.get();
    }
    /// Starts the thread now instead of with the first job. In a browser a thread can start only while the page's main
    /// thread is free, so a first job the main thread waits for could wait for ever.
    static void start();
    /// Whether the calling thread is the worker.
    static bool on_worker();

   private:
    Worker() = default;
    void post(std::function<void()> job);
};

/// The quantity a pattern's x axis holds, from its `units` attribute: `deg`/`degree(s)` 2θ in
/// degrees, `us`/`microsecond(s)` time of flight in µs, `Angstrom`/`A` d-spacing in Å,
/// `1/Angstrom` Q in Å⁻¹. The signs `°`, `µs` and `Å` count as the words.
enum class Axis { TwoTheta, TimeOfFlight, DSpacing, Q };
Axis axis_of_units(const std::string& units);

/// Where a pattern lies in its file: the signal dataset, the axis and errors datasets beside it,
/// and the signal's shape. A 1-D signal is one pattern; a 2-D signal is a series, one pattern per
/// row (the first dimension is the point).
struct Layout {
    std::string signal;  // absolute path of the signal dataset
    std::string axis;    // absolute path of the x axis dataset
    std::string errors;  // absolute path of the errors dataset, empty when there is none
    std::string units;   // the axis' `units` attribute
    Axis kind = Axis::TwoTheta;
    std::vector<std::size_t> shape;
    bool edges = false;  // the axis holds bin edges: one value more than the signal's row
    std::string norm;    // an azint file's `norm` beside the signal (pixels per bin), empty when not used
    std::string key_prefix;  // a DanMAX series names its points `<prefix><index>`; empty: zero-padded indices
    // An azint file's intensities are divided by `norm` (its entry's normalization_applied; true when it does not say),
    // so a bin's σ derived from them is √(I / norm), else √I.
    bool normalized = true;
    std::size_t points() const { return shape.size() == 2 ? shape[0] : 1; }
};

/// The rows of one pattern as the file gives them, x ascending or not; `sigma` empty when the file
/// has no errors.
struct Rows {
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sigma;  // the file's, or from the counts and the norm: only the file's can be 0
};

/// Find the pattern of a NeXus file: its `NXentry` (one whose `definition` is `NXazint1d`, else the root's
/// `default`, else the only one), its `NXdata` (the entry's `default`, else the only one), that group's `signal` and
/// `axes` attributes (the last axis is x), the errors (`<signal>_errors` or `errors` for an `NXazint1d` entry, else `errors` or `<signal>_errors`) and the axis' units. Bin edges
/// become centres. An `NXazint1d` entry also gives its `norm` and names its points as plaid-xrd exports them,
/// `<file name without extension>_<index>`. Without one, DanMAX's older files are read where plaid-xrd reads them:
/// `<entry>/data1d` (`I`, `2th` or `q`, `I_error`) and `<entry>/dataxrd1d` (`xrd`, `tth` or `q`, `xrd_error`), a 2θ
/// axis in degrees when it has no `units`. Throws std::invalid_argument naming what is missing, or when this build
/// reads no HDF5.
Layout layout(const std::string& path);
/// The patterns of a file of several TOF banks (crysta's reduced layout: one NXdata `data_bank<k>` per bank, its
/// calibration under `instrument/bank<k>`), in the order of k; otherwise the one `layout` finds. An entry naming a
/// default NXdata reads that one only.
std::vector<Layout> bank_layouts(const std::string& path);

/// The pattern of a 1-D signal, or row `point` of a 2-D one (its key: `point_key`). A series is read a whole HDF5 chunk
/// at a time, the chunk holding the point, and the last chunks read are kept for the next points. Without errors, an azint pattern's σ is √(I / norm)
/// (√I when the file says its intensities were not normalized) and its bins of norm 0, which no pixel reached, are
/// left out. Throws std::invalid_argument for a point out of range.
Rows read_rows(const std::string& path, const Layout& layout, std::size_t point = 0);

/// What a NeXus file says of its instrument, each value in edi's unit and only when the file gives it, under the
/// signal's entry or, for an NXsubentry without an instrument, its entry's:
/// `/<entry>/instrument/monochromator/wavelength` in Å, else that group's `energy` (keV or eV) as a wavelength; for a
/// pattern in an NXdata named `data_bank<k>`,
/// the NXdetector `/<entry>/instrument/bank<k>`'s `difc` (µs/Å), `difa` (µs/Å²), `tzero` (µs) and
/// `polar_angle` (degrees). A value without a `units` attribute, or in a unit edi does not know, is
/// refused naming its path: edi assumes no unit.
struct Metadata {
    std::optional<double> wavelength;
    std::optional<double> difc, difa, tzero, polar_angle;
};
Metadata metadata(const std::string& path, const Layout& layout);
/// Where a layout's signal lies: its NXdata group's name and the path of the entry above it, `/<entry>` or
/// `/<entry>/<subentry>`. Throws std::invalid_argument for a path that is not `/<entry>/<data>/<signal>` or deeper.
struct SignalPlace {
    std::string entry;
    std::string data;
};
SignalPlace signal_place(const std::string& signal);
/// The key of point `index` in a series of `count` points: the index zero-padded to the digits of
/// `count - 1`.
std::string point_key(std::size_t index, std::size_t count);
/// The index a key names in a series of `count` points; throws std::invalid_argument naming a key
/// of the wrong width, of anything but digits, or out of range.
std::size_t point_index(const std::string& key, std::size_t count);
/// The key of point `index` of the series `layout` finds: `<key_prefix><index>` when it has a prefix, else
/// `point_key(index, layout.points())`.
std::string point_key(const Layout& layout, std::size_t index);
/// The index `key` names in the series `layout` finds; throws std::invalid_argument for a key it does not name.
std::size_t point_index(const Layout& layout, const std::string& key);

/// Write the files `members` of the project folder `directory` ('/'-separated names relative to it) as an HDF5
/// project at `path`: each file byte for byte as a uint8 dataset `/entry/edi_project/<name>`, gzip level 4 in chunks
/// of at most 1 MiB, or the text `replaced` holds for it. Throws std::invalid_argument naming what failed, or when this build writes no HDF5.
void write_project_h5(const std::string& directory, const std::vector<std::string>& members, const std::string& path);
void write_project_h5(const std::string& directory, const std::vector<std::string>& members, const std::string& path,
                      const std::map<std::string, std::string>& replaced);
/// Whether the HDF5 project at `path` reads its links from where the file lies (ADR-0069); false when unreadable.
bool project_h5_links_marked(const std::string& path);

/// One file of an HDF5 project: its '/'-separated name under `/entry/edi_project` and its size in bytes.
struct ProjectH5Member {
    std::string name;
    std::uint64_t size = 0;
};

/// The refusal of a file that HDF5 cannot read: a damaged one, or one of another kind.
class UnreadableHdf5 : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

/// Read the files an HDF5 project holds, a chunk at a time. Every member is listed and checked before any data are
/// read (hard links only, each object reached once, groups and one-dimensional uint8 datasets only, bounded in count
/// and depth), then passed to `check`, sorted by name, which throws to refuse. Each member's bytes then go to `write`
/// in order, in chunks of at most 1 MiB, the last with `last` set (an empty member once, empty and last). Throws
/// std::invalid_argument when `path` holds no `/entry/edi_project`, a check fails, or this build reads no HDF5.
void read_project_h5(const std::string& path, const std::function<void(const std::vector<ProjectH5Member>&)>& check,
                     const std::function<void(const std::string& name, std::string_view chunk, bool last)>& write);

}  // namespace edi::nexus
