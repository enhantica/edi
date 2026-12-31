#pragma once

#include "../../fixtures/projects/example_roots.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <crysta/model.hpp>

#include "../../fixtures/e04_t9/stress.hpp"
#include "edi/online_link.hpp"

namespace e04_t9 {
inline constexpr auto linked_latp_scan = EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_latp-bm01_scan/project";
inline constexpr auto linked_wish_scan = EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project";
inline constexpr auto linked_pattern = EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_web/project";
inline constexpr auto nexus_pattern = EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_nexus/project";
inline constexpr auto copied_pattern = EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project";

inline std::string reference_project(const std::string& path) {
    // The NeXus case PROVENANCE.md identifies the copied project as its source.
    if (path == linked_pattern || path == nexus_pattern) return copied_pattern;
    return path;
}

// The linked examples keep these measured scan inputs beside their fixed projects.
inline std::string scan_observation(const std::string& path, std::string_view experiment) {
    const auto example = std::filesystem::path(path).parent_path();
    if (path == linked_latp_scan) return (example / "data/bm01.xye").string();
    if (path == linked_wish_scan) {
        if (!experiment.starts_with("wish_"))
            throw std::runtime_error("The linked WISH experiment must name its detector bank");
        return (example / "scan" / ("45350-" + std::string(experiment.substr(5)) + "raw.xye")).string();
    }
    return {};
}

inline void load_scan_observations(crysta::Project& reference, const std::string& path) {
    for (auto& experiment : reference.experiments) {
        const auto observation = scan_observation(path, experiment.name.value());
        if (!observation.empty()) crysta::read_ascii_data_into(experiment, observation);
    }
}

inline edi::Project load_calculation_input(const std::string& path) {
    auto project = edi::load_project(path);
    if (path == linked_pattern) {
        if (project.experiment().data)
            throw std::runtime_error("A linked project must open without measured data");
        const auto copied = edi::load_project(reference_project(path));
        if (!copied.experiment().data)
            throw std::runtime_error("The copied project must supply the independent measured pattern");
        project.experiment().data = copied.experiment().data;
    }
    if (path == linked_latp_scan || path == linked_wish_scan) {
        // Each linked scan opens with its template's link and none of the template's points.
        const auto& first = *project.experiments.front();
        const auto link = edi::online::data_link(first);
        const auto entry = std::filesystem::path(path).parent_path().filename().string() + "-scan-files";
        if (first.data || link.collection_id != entry || link.file_count != (path == linked_latp_scan ? 73 : 128))
            throw std::runtime_error("A linked scan must open without its template's points, linking its files");
        if (path == linked_latp_scan && project.sequential_fit.template_file != "latp_312.dat")
            throw std::runtime_error("The linked scan template must select latp_312.dat");
    }
    for (auto& experiment : project.experiments) {
        const auto observation = scan_observation(path, experiment->name.value());
        if (!observation.empty())
            experiment->data = edi::experiment_with_plain_data(*experiment, observation, false).experiment.data;
    }
    return project;
}

inline std::vector<std::string> projects() {
    std::vector<std::string> paths;
    for (const auto& entry : std::filesystem::directory_iterator(EDI_TEST_FIXED_EXAMPLES_DIR)) {
        const auto path = entry.path() / "project";
        const auto relative = path.generic_string();
        if (std::filesystem::exists(path / "project.edi")) paths.push_back(relative);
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
