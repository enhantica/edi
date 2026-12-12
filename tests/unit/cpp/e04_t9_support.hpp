#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../fixtures/e04_t9/stress.hpp"
#include "edi/online_link.hpp"

namespace e04_t9 {
// The LATP scan links its 73 files; the four-pattern case holds the same template with latp_312.dat's points.
inline constexpr auto linked_scan = "docs/user/cli/pd-xray-cwl_latp-bm01_scan/project";
inline constexpr auto copied_scan = "docs/user/cli/pd-xray-cwl_latp_scan-4f/project";
inline constexpr auto linked_series = "docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project";
inline constexpr auto linked_pattern = "docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project";
inline constexpr auto nexus_pattern = "docs/user/cli/pd-neut-cwl_lbco-hrpt_nexus/project";
inline constexpr auto copied_pattern = "docs/user/cli/pd-neut-cwl_lbco-hrpt/project";

// The WISH series links its 128 files, its first bank's template included. A copy of the project holding that
// bank's committed scan file, as the project held it before it was linked (every point with a nonzero s.u.,
// 4187 of them), is the series' independent reference.
inline std::string held_series() {
    static const std::string held = [] {
        namespace fs = std::filesystem;
        const fs::path source = linked_series;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto target = fs::temp_directory_path() / ("edi-e04-t9-held-" + std::to_string(stamp));
        fs::copy(source, target, fs::copy_options::recursive);
        std::ifstream scan(source.parent_path() / "scan" / "45350-2_9raw.xye");
        std::string rows, line;
        std::size_t id = 0;
        while (std::getline(scan, line)) {
            std::istringstream fields(line);
            std::string x, y, su;
            if (line.empty() || line[0] == '#' || !(fields >> x >> y >> su) || std::stod(su) == 0.0) continue;
            rows += x + ' ' + std::to_string(++id) + ' ' + y + ' ' + su + '\n';
        }
        if (id != 4187) throw std::runtime_error("The series' template file holds the 4187 points it held before");
        const auto experiment = target / "experiments" / "wish.edi";
        std::ifstream in(experiment);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        const std::string name = "_data_source.file_name 45350-2_9raw.xye\n";
        const auto start = text.find(name);
        const auto end = text.find("\n\ndata_", start);
        if (start == std::string::npos || end == std::string::npos)
            throw std::runtime_error("The series' first bank names its template file");
        text.replace(start, end + 1 - start,
                     name + "\nloop_\n_data.time_of_flight\n_data.id\n_data.intensity_meas\n_data.intensity_meas_su\n" + rows);
        std::ofstream(experiment, std::ios::binary | std::ios::trunc) << text;
        return target.string();
    }();
    return held;
}

inline std::string reference_project(const std::string& path) {
    if (path == linked_scan) return copied_scan;
    if (path == linked_series) return held_series();
    // The NeXus case PROVENANCE.md identifies the copied project as its source.
    if (path == linked_pattern || path == nexus_pattern) return copied_pattern;
    return path;
}

inline edi::Project load_calculation_input(const std::string& path) {
    auto project = edi::load_project(path);
    if (path == linked_scan || path == linked_pattern) {
        if (project.experiment().data)
            throw std::runtime_error("A linked project must open without measured data");
        if (path == linked_scan && project.sequential_fit.template_file != "latp_312.dat")
            throw std::runtime_error("The linked scan template must select latp_312.dat");
        const auto copied = edi::load_project(reference_project(path));
        if (!copied.experiment().data)
            throw std::runtime_error("The copied project must supply the independent measured pattern");
        project.experiment().data = copied.experiment().data;
    }
    if (path == linked_series) {
        const auto link = edi::online::data_link(*project.experiments.front());
        if (project.experiments.front()->data || link.file_count != 128 ||
            link.collection_id != "pd-neut-tof_y2cugamn4o12-wish_scan-32p-scan-files")
            throw std::runtime_error("The series' first bank must open without data, linking its 128 files");
        const auto held = edi::load_project(held_series());
        for (std::size_t b = 0; b < project.experiments.size(); ++b) {
            if (!held.experiments[b]->data)
                throw std::runtime_error("The held series must supply every bank's measured pattern");
            if (!project.experiments[b]->data) project.experiments[b]->data = held.experiments[b]->data;
        }
    }
    return project;
}

inline std::vector<std::string> projects() {
    std::vector<std::string> paths;
    for (const auto& entry : std::filesystem::directory_iterator("docs/user/cli")) {
        const auto path = entry.path() / "project";
        if (std::filesystem::exists(path / "project.edi")) paths.push_back(path.string());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}
inline std::uint64_t clock_ns() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
// Test-owned FIFO. Condition variables force overlap; no sleeps or timing guesses.
class OwnerQueue {
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::function<void()>> queue_;
   public:
    void post(std::function<void()> delivery) {
        std::lock_guard lock(mutex_);
        queue_.push_back(std::move(delivery));
        ready_.notify_one();
    }
    void one(std::chrono::seconds timeout = std::chrono::seconds(10)) {
        std::function<void()> delivery;
        {
            std::unique_lock lock(mutex_);
            if (!ready_.wait_for(lock, timeout, [&] { return !queue_.empty(); }))
                throw std::runtime_error(" I3 delivery failed to reach the owner queue");
            delivery = std::move(queue_.front());
            queue_.pop_front();
        }
        delivery();
    }
    bool try_one() {
        std::function<void()> delivery;
        {
            std::lock_guard lock(mutex_);
            if (queue_.empty()) return false;
            delivery = std::move(queue_.front());
            queue_.pop_front();
        }
        delivery();
        return true;
    }
    std::size_t pending() {
        std::lock_guard lock(mutex_);
        return queue_.size();
    }
    void drain() {
        for (;;) {
            { std::lock_guard lock(mutex_); if (queue_.empty()) return; }
            one();
        }
    }
};
class Barrier {
    std::mutex mutex_;
    std::condition_variable condition_;
    bool entered_ = false, released_ = false;
   public:
    void block() {
        std::unique_lock lock(mutex_);
        entered_ = true;
        condition_.notify_all();
        if (!condition_.wait_for(lock, std::chrono::seconds(10), [&] { return released_; }))
            throw std::runtime_error(" controlled job was never released");
    }
    void entered() {
        std::unique_lock lock(mutex_);
        if (!condition_.wait_for(lock, std::chrono::seconds(10), [&] { return entered_; }))
            throw std::runtime_error(" controlled worker never entered");
    }
    void release() { std::lock_guard lock(mutex_); released_ = true; condition_.notify_all(); }
};
}  // namespace e04_t9
