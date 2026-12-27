// SPDX-License-Identifier: BSD-3-Clause
#include "edi/cell_search.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>

#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/symmetry.hpp"

namespace edi {
namespace {

constexpr double kDegree = std::numbers::pi / 180.0;
// The limits of the search. All of them are our own choice, set on the powder examples of edi; none comes from a paper.
// What may change:
constexpr double kRange = 0.06;            // the largest relative change of a length
constexpr double kLargestShift = 1.0;      // of the zero, in degrees 2theta, and
constexpr double kShiftWidths = 30.0;      // at most so many widths of the measured peaks: narrow ones have a good zero
// When a cell is taken:
constexpr double kGoodStart = 0.45;        // a start this good that is the best cell near it needs no search
constexpr double kLeastScore = kGoodStart;  // a cell that was found is at least as good as such a start
constexpr double kClearlyBetter = 1.15;    // the score against the start's, and against the one with two like axes swapped
constexpr double kStandsOut = 1.15;        // the best cell against the next best one more than kOther away
constexpr double kOther = 0.01;
constexpr double kExplained = 0.92;        // the part of the measured peaks, by their height, that have a reflection of the cell
constexpr double kNearPeak = 0.5;          // a reflection within this part of a peak's full width at half height is at the peak
constexpr double kAboveChance = 2.0;       // that part against what any cell would have, in standard deviations of chance
constexpr double kEdge = 5e-4;             // a cell this near the edge of the range, or beyond it, is not taken
constexpr double kPeak = 0.02;             // of the highest one: a lower peak is not asked, and
constexpr std::size_t kPeaks = 30;         // at most so many are
constexpr double kLikeAxes = 0.1;          // two free lengths this near each other may be swapped
constexpr double kMainPhase = 2.0;         // the strongest phase against the next one, or it is not clear which is the main one
constexpr double kMultiple = 1e-3;         // how near a magnetic length comes to a whole multiple of the main phase's
// How the cells are gone through:
constexpr double kSkewRange = 0.03;        // how far one length may go from the common change in the wide scan
constexpr double kLongestStep = 0.004;     // the relative step of the wide scan; the shortest for 1, 2 and 3 free lengths:
constexpr std::array kShortestSteps{0.0005, 0.001, 0.002};
constexpr double kNearStep = 0.0005;       // the step around a good start
constexpr double kLastStep = 1.5e-4;       // the search ends with a step below this one
constexpr double kLargestWork = 6e7;       // the first scan's cells times shifts times reflections: above it the step grows
constexpr double kCoarsest = 0.008;        // up to this one; the start is kept when that is still too much
constexpr int kRounds = 40;                // of steps from one cell to a better one
constexpr double kApart = 0.5;             // the scan's peaks are at most this part of their mean distance wide
constexpr std::size_t kReflections = 400;  // the strongest ones of a phase and pattern that are compared
constexpr std::size_t kWideReflections = 120;  // and in the wide scan
constexpr std::size_t kKept = 24;          // the cells the wide scan hands on

using Scale = std::array<double, 3>;

struct Reflection {
    std::array<int, 3> hkl{};
    double area = 0.0;
    double correction = 0.0;  // the calculated position less the one of the wavelength or calibration alone
};

// One measured pattern on an even grid: 2theta, or the logarithm of the time of flight, along which a relative change
// of the cell is the same step everywhere and peaks have about one width.
struct Pattern {
    BraggPdExperiment* experiment = nullptr;
    bool tof = false;
    double first = 0.0, step = 1.0;
    std::vector<double> root;  // the square root of the measured peaks; 0 where nothing is measured
    std::vector<char> measured;
    double width = 0.0;  // the peaks' full width at half height, in steps
    std::array<double, 3> calibration{};  // d to time of flight: linear, quadratic, reciprocal
    double offset = 0.0, wavelength = 0.0;
    bool shifts = false;

    double place(double x) const { return ((tof ? std::log(x) : x) - first) / step; }
    // The position of spacing `d` without the offset; not a number when it has none.
    double position(double d) const {
        if (tof) return calibration[0] * d + calibration[1] * d * d + calibration[2] / d;
        const double sine = wavelength / (2.0 * d);
        return sine < 1.0 ? 2.0 * std::asin(sine) / kDegree : std::numeric_limits<double>::quiet_NaN();
    }
};

double value_of(const Parameter& parameter) { return parameter.value.get(); }

std::array<Parameter*, 3> lengths_of(Structure& structure) {
    return {&structure.cell.length_a, &structure.cell.length_b, &structure.cell.length_c};
}

// 1/d of h k l in the structure's cell with its lengths multiplied by `scale`.
struct Metric {
    std::array<double, 6> g{};
    Metric(Structure& structure, const Scale& scale) {
        const double a = value_of(structure.cell.length_a) * scale[0], b = value_of(structure.cell.length_b) * scale[1],
                     c = value_of(structure.cell.length_c) * scale[2];
        const double ca = std::cos(value_of(structure.cell.angle_alpha) * kDegree),
                     cb = std::cos(value_of(structure.cell.angle_beta) * kDegree),
                     cg = std::cos(value_of(structure.cell.angle_gamma) * kDegree);
        const double form = 1.0 - ca * ca - cb * cb - cg * cg + 2.0 * ca * cb * cg;
        g = {(1.0 - ca * ca) / (a * a * form),          (1.0 - cb * cb) / (b * b * form),
             (1.0 - cg * cg) / (c * c * form),          2.0 * (ca * cb - cg) / (a * b * form),
             2.0 * (ca * cg - cb) / (a * c * form),     2.0 * (cb * cg - ca) / (b * c * form)};
    }
    double spacing(const std::array<int, 3>& r) const {
        const double h = r[0], k = r[1], l = r[2];
        return 1.0 / std::sqrt(g[0] * h * h + g[1] * k * k + g[2] * l * l + g[3] * h * k + g[4] * h * l + g[5] * k * l);
    }
};

// The background under the peaks by clipping (C. G. Ryan et al., Nucl. Instrum. Methods B 34 (1988) 396), on the
// square root of the counts.
std::vector<double> clipped(std::vector<double> v, std::size_t window) {
    std::vector<double> next(v);
    for (std::size_t w = window; w > 0; --w) {
        for (std::size_t i = w; i + w < v.size(); ++i) next[i] = std::min(v[i], 0.5 * (v[i - w] + v[i + w]));
        v = next;
    }
    return v;
}

std::vector<double> smoothed(const std::vector<double>& v, double fwhm) {
    const double sigma = fwhm / 2.3548;
    if (sigma < 0.3) return v;
    const int reach = static_cast<int>(3.5 * sigma) + 1;
    std::vector<double> kernel(static_cast<std::size_t>(reach) + 1);
    double sum = 0.0;
    for (int k = 0; k <= reach; ++k) {
        kernel[static_cast<std::size_t>(k)] = std::exp(-0.5 * (k / sigma) * (k / sigma));
        sum += (k == 0 ? 1.0 : 2.0) * kernel[static_cast<std::size_t>(k)];
    }
    const int n = static_cast<int>(v.size());
    std::vector<double> out(v.size());
    for (int i = 0; i < n; ++i) {
        double total = kernel[0] * v[static_cast<std::size_t>(i)];
        for (int k = 1; k <= reach; ++k) {
            const double weight = kernel[static_cast<std::size_t>(k)];
            if (i >= k) total += weight * v[static_cast<std::size_t>(i - k)];
            if (i + k < n) total += weight * v[static_cast<std::size_t>(i + k)];
        }
        out[static_cast<std::size_t>(i)] = total / sum;
    }
    return out;
}

// The full width at half height of the peaks: the median over the highest separate ones.
double peak_width(const std::vector<double>& root) {
    std::vector<std::pair<double, std::size_t>> tops;
    for (std::size_t i = 1; i + 1 < root.size(); ++i)
        if (root[i] > 0.0 && root[i] >= root[i - 1] && root[i] > root[i + 1]) tops.emplace_back(root[i], i);
    std::sort(tops.rbegin(), tops.rend());
    std::vector<double> widths;
    std::vector<char> taken(root.size(), 0);
    for (const auto& [top, i] : tops) {
        if (taken[i] != 0) continue;
        // `root` is a square root, so half the height is this much of it.
        const double half = top * std::numbers::sqrt2 / 2.0;
        std::size_t low = i, high = i;
        while (low > 0 && root[low] > half) --low;
        while (high + 1 < root.size() && root[high] > half) ++high;
        for (std::size_t k = low; k <= high; ++k) taken[k] = 1;
        widths.push_back(static_cast<double>(high - low) - 1.0);
        if (widths.size() == 20) break;
    }
    if (widths.empty()) return 2.0;
    std::nth_element(widths.begin(), widths.begin() + static_cast<std::ptrdiff_t>(widths.size() / 2), widths.end());
    return std::max(2.0, widths[widths.size() / 2]);
}

// Fills the pattern from the experiment's data; false when it holds too little.
bool read_pattern(Pattern& pattern) {
    const auto& experiment = *pattern.experiment;
    if (!experiment.data || experiment.calculation_only) return false;
    const auto& data = *experiment.data;
    if (data.two_theta.has_value() == data.time_of_flight.has_value()) return false;
    const std::vector<double>& axis = data.axis();
    const std::vector<double>& counts = data.intensity_meas;
    const std::vector<double>& errors = data.intensity_meas_su;
    if (axis.size() < 50 || counts.size() != axis.size() || !(axis.back() > axis.front())) return false;
    if (pattern.tof && !(axis.front() > 0.0)) return false;
    const auto at = [&pattern](double x) { return pattern.tof ? std::log(x) : x; };
    std::vector<double> gaps;
    for (std::size_t i = 1; i < axis.size(); ++i) gaps.push_back(at(axis[i]) - at(axis[i - 1]));
    std::nth_element(gaps.begin(), gaps.begin() + static_cast<std::ptrdiff_t>(gaps.size() / 2), gaps.end());
    const double span = at(axis.back()) - at(axis.front());
    pattern.first = at(axis.front());
    pattern.step = std::max(gaps[gaps.size() / 2], span / 20000.0);
    if (!(pattern.step > 0.0) || !std::isfinite(span)) return false;
    const auto size = static_cast<std::size_t>(span / pattern.step) + 1;
    std::vector<double> sum(size), variance(size), count(size);
    const bool marked = data.calc_status.size() == axis.size();
    for (std::size_t i = 0; i < axis.size(); ++i) {
        if (!std::isfinite(counts[i]) || (marked && data.calc_status[i] == "excl")) continue;
        const auto k = std::min(size - 1, static_cast<std::size_t>(std::lround((at(axis[i]) - pattern.first) / pattern.step)));
        sum[k] += counts[i];
        if (errors.size() == axis.size() && std::isfinite(errors[i])) variance[k] += errors[i] * errors[i];
        count[k] += 1.0;
    }
    pattern.measured.assign(size, 0);
    std::vector<double> mean(size);
    std::size_t last = size, used = 0;
    for (std::size_t k = 0; k < size; ++k) {
        if (count[k] == 0.0) continue;
        mean[k] = sum[k] / count[k];
        variance[k] /= count[k] * count[k];
        pattern.measured[k] = 1;
        ++used;
        // A short gap is one of an uneven grid; a long one is a region left out, bridged for the background only.
        if (last != size && k - last > 1)
            for (std::size_t j = last + 1; j < k; ++j) {
                const double part = static_cast<double>(j - last) / static_cast<double>(k - last);
                mean[j] = mean[last] + part * (mean[k] - mean[last]);
                variance[j] = variance[last];
                pattern.measured[j] = k - last <= 4 ? 1 : 0;
            }
        last = k;
    }
    if (used < 50) return false;
    const double least = std::min(0.0, *std::min_element(mean.begin(), mean.end()));
    std::vector<double> height(size);
    for (std::size_t k = 0; k < size; ++k) height[k] = std::sqrt(mean[k] - least);
    const auto under = clipped(smoothed(height, 3.0), std::max<std::size_t>(10, size / 40));
    pattern.root.assign(size, 0.0);
    for (std::size_t k = 0; k < size; ++k) {
        const double net = mean[k] - least - under[k] * under[k] - 2.0 * std::sqrt(variance[k]);
        if (pattern.measured[k] != 0 && net > 0.0) pattern.root[k] = std::sqrt(net);
    }
    pattern.width = peak_width(pattern.root);
    return std::any_of(pattern.root.begin(), pattern.root.end(), [](double v) { return v > 0.0; });
}

// How many h k l share a reflection of the powder pattern.
int multiplicity(const std::vector<std::array<int, 9>>& rotations, const std::array<int, 3>& r) {
    std::set<std::array<int, 3>> members;
    for (const auto& m : rotations) {
        const std::array<int, 3> image{r[0] * m[0] + r[1] * m[3] + r[2] * m[6], r[0] * m[1] + r[1] * m[4] + r[2] * m[7],
                                       r[0] * m[2] + r[1] * m[5] + r[2] * m[8]};
        members.insert(image);
        members.insert({-image[0], -image[1], -image[2]});
    }
    return std::max(1, static_cast<int>(members.size()));
}

struct PhasePattern {
    std::size_t pattern = 0;
    std::vector<Reflection> reflections;
    std::vector<double> weights;  // the square root of the areas
    double scale = 1.0;           // the link's
};

struct Phase {
    Structure* structure = nullptr;
    std::vector<PhasePattern> parts;
    double strength = 0.0;
    std::vector<std::vector<int>> axes;  // the lengths that move together, one entry per free length
    std::string kept;                    // why the cell is not searched
    std::vector<std::array<int, 9>> rotations;
    std::vector<std::map<std::array<int, 3>, Reflection>> found;  // every reflection collected, one map per part
};

// The lengths of a structure that may move, each with those symmetry ties to it.
void read_axes(Phase& phase, Project& project, const std::optional<std::set<std::string>>& allowed) {
    const auto lengths = lengths_of(*phase.structure);
    std::map<const Parameter*, std::pair<bool, std::string>> free;
    for (const auto& entry : parameter_entries(project))
        if (entry.category == "cell") free[entry.parameter] = {entry.refinable, entry.path};
    std::vector<int> own;  // the lengths symmetry leaves free
    for (int i = 0; i < 3; ++i) {
        const auto& length = *lengths[static_cast<std::size_t>(i)];
        if (!(value_of(length) > 0.0)) {
            phase.kept = "invalid_cell";
            return;
        }
        if (length.dependence == Dependence::Constrained) {
            phase.kept = "constrained_cell";
            return;
        }
        const auto found = free.find(&length);
        if (found == free.end() || !found->second.first) continue;
        own.push_back(i);
        if (!allowed || allowed->contains(found->second.second)) phase.axes.push_back({i});
    }
    for (int i = 0; i < 3; ++i) {
        if (own.empty() || std::find(own.begin(), own.end(), i) != own.end()) continue;
        // The free length with the same value; the first one when a file states a tied length that differs.
        const auto same = std::find_if(own.begin(), own.end(), [&](int j) {
            return std::abs(value_of(*lengths[static_cast<std::size_t>(i)]) / value_of(*lengths[static_cast<std::size_t>(j)]) - 1.0) < 1e-6;
        });
        const int with = same == own.end() ? own.front() : *same;
        for (auto& axis : phase.axes)
            if (axis.front() == with) axis.push_back(i);
    }
    if (phase.axes.empty()) phase.kept = "no_free_length";
}

// Adds the reflections the pattern of `calculated`, a copy of the project with `scale` on the phase's cell, holds.
void add_reflections(std::map<std::array<int, 3>, Reflection>& all, const Pattern& pattern,
                     const BraggPdExperiment& calculated, Structure& structure, const Scale& scale,
                     const std::vector<std::array<int, 9>>& rotations, bool equal) {
    const auto& refln = calculated.refln;
    const Metric metric(structure, scale);
    const bool xray = calculated.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    const bool total = refln.f_squared_total_calc.size() == refln.size();
    for (std::size_t row = 0; row < refln.size(); ++row) {
        if (refln.structure_id[row] != structure.name.value()) continue;
        const std::array<int, 3> hkl{refln.index_h[row], refln.index_k[row], refln.index_l[row]};
        if (all.contains(hkl)) continue;
        const double d = refln.d_spacing[row];
        if (!(d > 0.0) || std::abs(metric.spacing(hkl) / d - 1.0) > 1e-3) continue;
        double squared = equal ? 1.0 : total ? refln.f_squared_total_calc[row] : refln.f_squared_calc[row];
        const double bare = pattern.position(d);
        if (!(squared > 0.0) || !std::isfinite(bare)) continue;
        double lorentz = d * d * d * d;
        if (!pattern.tof) {
            const double theta = 0.5 * bare * kDegree;
            const double cosine = std::cos(2.0 * theta);
            lorentz = (xray ? 0.5 * (1.0 + cosine * cosine) : 1.0) / (std::sin(theta) * std::sin(2.0 * theta));
        }
        Reflection reflection{hkl, squared * std::abs(lorentz) * multiplicity(rotations, hkl), 0.0};
        const double correction = refln.position[row] - bare;
        reflection.correction = std::isfinite(correction) && std::abs(correction) < 0.02 * std::abs(bare) + 1.0 ? correction : pattern.offset;
        all.emplace(hkl, reflection);
    }
}

// How well the reflections of a phase lie on the measured peaks: the correlation of the square roots of both, every
// peak of the calculated pattern a Gaussian of the smoothing's own width, at the best shift of the zero.
class Scorer {
public:
    // Peaks as wide as the measured ones, or as far as `relative`, a change of the cell, moves them on average.
    Scorer(const std::vector<Pattern>& patterns, const Phase& phase, double relative, bool wide = false)
        : patterns_(patterns), phase_(phase), most_(wide ? kWideReflections : kReflections), stride_(wide ? 0.25 : 0.15) {
        for (const auto& part : phase.parts) {
            const auto& pattern = patterns[part.pattern];
            // The square root of a Gaussian is wider than it by the square root of two.
            const double own = std::numbers::sqrt2 * pattern.width;
            Level level;
            level.width = std::max(own, 1.5 * relative * spread(pattern, part, phase));
            const auto root = smoothed(pattern.root, std::sqrt(level.width * level.width - own * own));
            // Less its own mean over a wide stretch, so a dense part of the pattern agrees with no cell in particular.
            const auto mean = smoothed(root, 8.0 * level.width);
            level.curve = std::vector<double>(root.size());
            double sum = 0.0;
            for (std::size_t k = 0; k < root.size(); ++k) {
                level.curve[k] = root[k] - mean[k];
                sum += level.curve[k] * level.curve[k];
            }
            level.norm = std::sqrt(sum);
            level.curve = smoothed(level.curve, level.width);
            levels_.push_back(std::move(level));
        }
    }

    // How many grid steps a peak moves for a relative change of the cell by one, averaged over the pattern.
    static double spread(const Pattern& pattern, const PhasePattern& part, const Phase& phase) {
        if (pattern.tof) return 1.0 / pattern.step;
        const Metric metric(*phase.structure, {1, 1, 1});
        double weight = 0.0, moved = 0.0;
        for (std::size_t i = 0; i < part.reflections.size(); ++i) {
            const double at = pattern.position(metric.spacing(part.reflections[i].hkl));
            if (!std::isfinite(at)) continue;
            moved += part.weights[i] * std::min(3.0, 2.0 * std::tan(0.5 * at * kDegree));
            weight += part.weights[i];
        }
        return weight > 0.0 ? moved / weight / kDegree / pattern.step : 1.0 / pattern.step;
    }

    // The change of the cell the wide scan can step by: peaks smoothed to it still stand apart.
    static double wide_step(const std::vector<Pattern>& patterns, const Phase& phase) {
        double step = kLongestStep;
        for (const auto& part : phase.parts) {
            const auto& pattern = patterns[part.pattern];
            double sum = 0.0, squares = 0.0;
            for (const double w : part.weights) {
                sum += w;
                squares += w * w;
            }
            if (squares <= 0.0) continue;
            // As many equal peaks as carry the pattern.
            const double distance = static_cast<double>(pattern.root.size()) * squares / (sum * sum);
            const double width = std::max(std::numbers::sqrt2 * pattern.width, kApart * distance);
            step = std::min(step, width / (1.5 * spread(pattern, part, phase)));
        }
        return std::max(step, kShortestSteps[std::min<std::size_t>(phase.axes.size(), 3) - 1]);
    }

    // The shifts tried for a part of the phase, times its reflections, summed over the patterns: the work of one cell.
    double work() const {
        double sum = 0.0;
        for (std::size_t p = 0; p < phase_.parts.size(); ++p) {
            const auto count = static_cast<double>(std::min(most_, phase_.parts[p].reflections.size()));
            sum += count * (2.0 * std::floor(largest_shift(patterns_[phase_.parts[p].pattern]) / first_stride(levels_[p])) + 1.0);
        }
        return sum;
    }

    // The mean score over the patterns; the shift of each, in degrees, in `shifts`. No shift with `still`.
    double operator()(const Scale& scale, std::vector<double>& shifts, bool still = false) {
        const Metric metric(*phase_.structure, scale);
        shifts.assign(phase_.parts.size(), 0.0);
        double total = 0.0, weight = 0.0;
        for (std::size_t p = 0; p < phase_.parts.size(); ++p) {
            const auto& part = phase_.parts[p];
            const auto& pattern = patterns_[part.pattern];
            const auto& level = levels_[p];
            const double size = static_cast<double>(level.curve.size());
            places_.clear();
            for (std::size_t i = 0; i < std::min(most_, part.reflections.size()); ++i) {
                const double x = pattern.position(metric.spacing(part.reflections[i].hkl)) + part.reflections[i].correction;
                if (!std::isfinite(x) || (pattern.tof && !(x > 0.0))) continue;
                const double k = pattern.place(x);
                if (k > -kLargestShift / pattern.step && k < size + kLargestShift / pattern.step) places_.push_back({k, part.weights[i], 0.0});
            }
            std::sort(places_.begin(), places_.end(), [](const Place& a, const Place& b) { return a.at < b.at; });
            overlap(level);
            const double finest = std::max(0.5, stride_ * level.width);
            const double limit = still ? 0.0 : largest_shift(pattern);
            // The curve is smooth over half a width: step by that first, then halve around the best.
            double stride = first_stride(level), best = 0.0, at = 0.0;
            const auto look = [&](double shift) {
                if (std::abs(shift) > limit) return;
                const double value = agreement(level, pattern, shift);
                if (value > best) {
                    best = value;
                    at = shift;
                }
            };
            const int reach = static_cast<int>(limit / stride);
            for (int s = -reach; s <= reach; ++s) look(s * stride);
            while (limit > 0.0 && stride > finest) {
                stride *= 0.5;
                const double middle = at;
                look(middle - stride);
                look(middle + stride);
            }
            shifts[p] = at * pattern.step;
            total += best;
            weight += 1.0;
        }
        return weight > 0.0 ? total / weight : 0.0;
    }

private:
    struct Level {
        std::vector<double> curve;
        double width = 1.0, norm = 0.0;
    };

    // In steps of the grid.
    static double largest_shift(const Pattern& pattern) {
        return pattern.shifts ? std::min(kLargestShift / pattern.step, kShiftWidths * pattern.width) : 0.0;
    }
    double first_stride(const Level& level) const { return std::max({0.5, stride_ * level.width, 0.4 * level.width}); }

    // One calculated peak: its place on the grid, its height, and its share of the pattern's own square sum.
    struct Place {
        double at = 0.0, height = 0.0, share = 0.0;
    };

    // The shares of the places, overlaps with their neighbours included. A shift of all leaves them as they are.
    void overlap(const Level& level) {
        const double sigma = level.width / 2.3548, near = 4.0 * sigma;
        for (auto& place : places_) place.share = place.height * place.height;
        for (std::size_t i = 0; i < places_.size(); ++i)
            for (std::size_t j = i + 1; j < places_.size() && places_[j].at - places_[i].at < near; ++j) {
                const double apart = (places_[j].at - places_[i].at) / sigma;
                const double both = places_[i].height * places_[j].height * std::exp(-0.25 * apart * apart);
                places_[i].share += both;
                places_[j].share += both;
            }
    }

    double agreement(const Level& level, const Pattern& pattern, double shift) const {
        const double limit = static_cast<double>(level.curve.size()) - 1.0;
        const double sigma = level.width / 2.3548;
        double sum = 0.0, own = 0.0;
        for (const auto& place : places_) {
            const double x = place.at + shift;
            if (x < 0.0 || x >= limit) continue;
            const auto k = static_cast<std::size_t>(x);
            if (pattern.measured[k] == 0) continue;
            const double part = x - static_cast<double>(k);
            sum += place.height * ((1.0 - part) * level.curve[k] + part * level.curve[k + 1]);
            own += place.share;
        }
        // The sums over the grid of a peak times the pattern, smoothed by it, and of the product of two peaks.
        const double scale = std::sqrt(2.0 * std::numbers::pi) * sigma / std::sqrt(std::sqrt(std::numbers::pi) * sigma);
        return own > 0.0 && level.norm > 0.0 ? scale * sum / (std::sqrt(own) * level.norm) : 0.0;
    }

    const std::vector<Pattern>& patterns_;
    const Phase& phase_;
    std::size_t most_;
    double stride_;
    std::vector<Level> levels_;
    std::vector<Place> places_;
};

struct Candidate {
    double score = 0.0;
    std::vector<double> factors;  // one per free length
};

class Search {
public:
    Search(Project& project, const CellSearchOptions& options) : project_(project), options_(options) {}

    void run(CellSearchResult& result) {
        if (!read(result)) return;
        const auto changes = search(result);
        // Nothing is written before this point, so a Stop or an exception leaves the project as it was.
        if (cancelled()) result.reason = "cancelled";
        if (result.reason.empty() && changes.empty()) result.reason = "start_agrees";
        if (result.reason.empty()) result.reason = write(changes, result);
        for (const auto& change : result.changes)
            if (change.path.find(".cell.") != std::string::npos)
                result.largest_change = std::max(result.largest_change, std::abs(change.value / change.start - 1.0));
    }

private:
    struct Change {
        Parameter* parameter = nullptr;
        double value = 0.0;
    };

    bool cancelled() const { return options_.should_cancel && options_.should_cancel(); }

    // Writes all of `changes` and returns nothing, or writes none and returns why: the relations of the project do not hold
    // with them, or a structure's symmetry modes from its file, whose norms belong to the cell.
    std::string write(const std::vector<Change>& changes, CellSearchResult& result) {
        std::vector<CellSearchChange> listed;
        std::vector<std::pair<Parameter*, double>> before;
        for (const auto& entry : parameter_entries(project_)) {
            if (entry.parameter == nullptr) continue;
            before.emplace_back(entry.parameter, value_of(*entry.parameter));
            for (const auto& change : changes)
                if (change.parameter == entry.parameter) listed.push_back({entry.path, value_of(*entry.parameter), change.value});
        }
        std::stable_partition(listed.begin(), listed.end(), [](const auto& change) { return change.path.find(".cell.") != std::string::npos; });
        const auto back = [&before] {
            for (const auto& [parameter, value] : before) parameter->value = value;
        };
        std::optional<Project> own;
        if (detail::has_magnetic_mode_families(project_)) own.emplace(project_);
        try {
            for (const auto& change : changes) change.parameter->value = change.value;
            if (!apply_relations(project_)) {
                back();
                return "not_applied";
            }
            if (own) {
                try {
                    detail::check_mode_amplitude_edit(*own, project_);
                } catch (const std::invalid_argument&) {
                    back();
                    return "modes_need_the_cell";
                }
            }
        } catch (...) {
            back();
            throw;
        }
        result.changes = std::move(listed);
        return {};
    }

    bool read(CellSearchResult& result) {
        for (const auto index : fit_context(project_)) {
            auto& experiment = *project_.experiments[index];
            const std::string name = experiment.name.value();
            if (!options_.experiments.empty() &&
                std::find(options_.experiments.begin(), options_.experiments.end(), name) == options_.experiments.end())
                continue;
            Pattern pattern;
            pattern.experiment = &experiment;
            pattern.tof = experiment.experiment_type.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
            const auto& instrument = experiment.instrument;
            if (pattern.tof) {
                pattern.calibration = {value_of(instrument.calib_d_to_tof_linear), value_of(instrument.calib_d_to_tof_quadratic),
                                       value_of(instrument.calib_d_to_tof_reciprocal)};
                pattern.offset = value_of(instrument.calib_d_to_tof_offset);
                if (!(pattern.calibration[0] > 0.0)) continue;
            } else {
                if (!instrument.setup_wavelength || !(value_of(*instrument.setup_wavelength) > 0.0)) continue;
                pattern.wavelength = value_of(*instrument.setup_wavelength);
                pattern.shifts = instrument.calib_twotheta_offset.has_value() &&
                                 instrument.calib_twotheta_offset->dependence == Dependence::Independent;
                pattern.offset = instrument.calib_twotheta_offset ? value_of(*instrument.calib_twotheta_offset) : 0.0;
            }
            patterns_.push_back(std::move(pattern));
        }
        if (patterns_.empty()) return result.reason = "no_powder_pattern", false;
        Project trial(project_);
        if (!calculate(trial, result)) return result.reason = "not_calculated", false;
        // The calculation marks the points the project leaves out.
        for (auto& pattern : patterns_) {
            auto* own = pattern.experiment;
            pattern.experiment = same(trial, *own);
            const bool usable = pattern.experiment != nullptr && read_pattern(pattern);
            pattern.experiment = own;
            if (!usable) pattern.root.clear();
        }
        std::erase_if(patterns_, [](const Pattern& pattern) { return pattern.root.empty(); });
        if (patterns_.empty()) return result.reason = "no_peaks", false;
        for (auto& structure : project_.structures) {
            Phase phase;
            phase.structure = structure.get();
            for (std::size_t i = 0; i < patterns_.size(); ++i)
                for (const auto& link : patterns_[i].experiment->linked_structures)
                    if (link->structure_id.value() == structure->name.value() && link->enabled) {
                        PhasePattern part;
                        part.pattern = i;
                        part.scale = value_of(link->scale);
                        phase.parts.push_back(std::move(part));
                    }
            if (phase.parts.empty()) continue;
            read_axes(phase, project_, options_.lengths);
            try {
                phase.rotations = space_group_rotations(structure->space_group);
            } catch (const std::exception&) {
                phase.rotations = {{1, 0, 0, 0, 1, 0, 0, 0, 1}};
            }
            phase.found.resize(phase.parts.size());
            collect(phase, trial, {1, 1, 1});
            settle(phase);
            phases_.push_back(std::move(phase));
        }
        if (phases_.empty()) return result.reason = "no_phase", false;
        // A magnetic phase of its own that belongs to the crystal of another phase is carried with it.
        const auto carried = [this](const Phase& phase) {
            return std::any_of(phases_.begin(), phases_.end(), [&](const Phase& other) {
                return !structure_magnetic(*other.structure) && same_crystal(other, phase);
            });
        };
        for (auto& phase : phases_)
            if (!carried(phase) && (main_ == nullptr || phase.strength > main_->strength)) main_ = &phase;
        if (main_ == nullptr) main_ = &phases_.front();
        result.structure = main_->structure->name.value();
        if (!main_->kept.empty()) return result.reason = main_->kept, false;
        for (const auto& phase : phases_)
            if (&phase != main_ && !same_crystal(*main_, phase) && main_->strength < kMainPhase * phase.strength)
                return result.reason = "main_phase_unclear", false;
        // The norms of symmetry modes from a file belong to its cell.
        if (detail::has_magnetic_mode_families(project_) &&
            std::any_of(phases_.begin(), phases_.end(), [this](const Phase& phase) {
                return structure_magnetic(*phase.structure) && (&phase == main_ || same_crystal(*main_, phase));
            }))
            return result.reason = "modes_need_the_cell", false;
        return true;
    }

    static BraggPdExperiment* same(Project& project, const BraggPdExperiment& own) {
        for (auto& experiment : project.experiments)
            if (experiment->name.value() == own.name.value()) return experiment.get();
        return nullptr;
    }

    static bool calculate(Project& trial, CellSearchResult& result) {
        try {
            ++result.calculations;
            trial.calculate(DueEstimates::Defer);
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    void collect(Phase& phase, Project& trial, const Scale& scale) const {
        // A phase whose intensities are free has none of its own that say anything before a fit.
        const bool equal = calc_method_token(*phase.structure) != "rietveld" || phase.structure->atom_sites.empty();
        for (std::size_t i = 0; i < phase.parts.size(); ++i) {
            const auto& pattern = patterns_[phase.parts[i].pattern];
            if (auto* calculated = same(trial, *pattern.experiment))
                add_reflections(phase.found[i], pattern, *calculated, *phase.structure, scale, phase.rotations, equal);
        }
    }

    // Keeps the strongest reflections of what was collected.
    static void settle(Phase& phase) {
        phase.strength = 0.0;
        for (std::size_t i = 0; i < phase.parts.size(); ++i) {
            auto& part = phase.parts[i];
            part.reflections.clear();
            for (const auto& [hkl, reflection] : phase.found[i]) part.reflections.push_back(reflection);
            const auto count = std::min(kReflections, part.reflections.size());
            std::partial_sort(part.reflections.begin(), part.reflections.begin() + static_cast<std::ptrdiff_t>(count),
                              part.reflections.end(), [](const auto& a, const auto& b) { return a.area > b.area; });
            part.reflections.resize(count);
            part.weights.clear();
            for (const auto& reflection : part.reflections) {
                part.weights.push_back(std::sqrt(reflection.area));
                phase.strength += reflection.area * std::abs(part.scale);
            }
        }
    }

    static Scale scale_of(const Phase& phase, const std::vector<double>& factors) {
        Scale scale{1, 1, 1};
        for (std::size_t i = 0; i < phase.axes.size(); ++i)
            for (const int length : phase.axes[i]) scale[static_cast<std::size_t>(length)] = factors[i];
        return scale;
    }

    static int steps_of(double range, double step) { return static_cast<int>(std::lround(range / step)); }

    // The step of the wide scan: as fine as the peaks ask for, but coarser where that is more than kLargestWork. It counts
    // the work and not the time, so that a project ends the same on every computer. 0 when the coarsest is too much.
    double first_step(const Phase& phase) const {
        double step = Scorer::wide_step(patterns_, phase);
        while (true) {
            const double across = 2.0 * steps_of(kSkewRange, step) + 1.0;
            const double cells = (2.0 * steps_of(kRange, step) + 1.0) * std::pow(across, static_cast<double>(phase.axes.size()) - 1.0);
            const double work = cells * Scorer(patterns_, phase, step, true).work();
            if (work <= kLargestWork) return step;
            if (step >= kCoarsest) return 0.0;
            step = std::min(kCoarsest, 1.15 * step);
        }
    }

    // Every cell of the wide scan: a common change, and each further length up to kSkewRange from it.
    std::vector<Candidate> wide(const Phase& phase, double step, CellSearchResult& result) {
        Scorer score(patterns_, phase, step, true);
        const std::size_t n = phase.axes.size();
        const int common = steps_of(kRange, step);
        const int skew = steps_of(kSkewRange, step);
        std::vector<Candidate> all;
        std::vector<double> shifts;
        std::vector<int> at(n, -skew);
        for (int c = -common; c <= common; ++c) {
            at.assign(n, -skew);
            at[0] = 0;
            while (true) {
                Candidate candidate;
                for (std::size_t i = 0; i < n; ++i)
                    candidate.factors.push_back(std::clamp(1.0 + (c + at[i]) * step, 1.0 - kRange, 1.0 + kRange));
                candidate.score = score(scale_of(phase, candidate.factors), shifts);
                ++result.cells;
                all.push_back(std::move(candidate));
                std::size_t i = 1;
                while (i < n && ++at[i] > skew) at[i++] = -skew;
                if (i >= n) break;
            }
            if (cancelled()) return {};
        }
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
        std::vector<Candidate> kept;
        for (auto& candidate : all) {
            const bool near = std::any_of(kept.begin(), kept.end(), [&](const Candidate& other) {
                double apart = 0.0;
                for (std::size_t i = 0; i < n; ++i) apart = std::max(apart, std::abs(other.factors[i] - candidate.factors[i]));
                return apart < 1.5 * step;
            });
            if (!near) kept.push_back(std::move(candidate));
            if (kept.size() == kKept) break;
        }
        return kept;
    }

    // Climbs from the candidate with steps of `step` along every length and all of them together.
    void climb(const Phase& phase, Scorer& score, Candidate& candidate, double step, CellSearchResult& result) const {
        std::vector<double> shifts;
        candidate.score = score(scale_of(phase, candidate.factors), shifts);
        const std::size_t n = candidate.factors.size();
        for (int round = 0; round < kRounds; ++round) {
            Candidate best = candidate;
            for (std::size_t i = 0; i < n + (n > 1 ? 1 : 0); ++i)
                for (const double move : {-2.0 * step, -step, step, 2.0 * step}) {
                    Candidate next = candidate;
                    bool inside = true;
                    for (std::size_t j = 0; j < n; ++j) {
                        if (i == j || i == n) next.factors[j] += move;
                        inside = inside && std::abs(next.factors[j] - 1.0) <= kRange + 1e-9;
                    }
                    if (!inside) continue;
                    next.score = score(scale_of(phase, next.factors), shifts);
                    ++result.cells;
                    if (next.score > best.score) best = std::move(next);
                }
            if (best.score <= candidate.score * (1.0 + 1e-9)) break;
            candidate = std::move(best);
        }
    }

    // The best cell, and in `next` the score of the best one that is another cell. The wide scan runs once: `seeds`
    // keeps its cells for a second call.
    Candidate best_of(const Phase& phase, CellSearchResult& result, double& next, std::vector<Candidate>& seeds) {
        // With the reflections of the second call the work may be too much for a scan, which does not run again.
        double step = first_step(phase);
        if (step == 0.0) step = kCoarsest;
        if (seeds.empty()) seeds = wide(phase, step, result);
        auto kept = seeds;
        const std::vector<double> own(phase.axes.size(), 1.0);
        kept.push_back({0.0, own});
        while (true) {
            step *= 0.5;
            Scorer score(patterns_, phase, step);
            for (auto& candidate : kept) {
                if (cancelled()) return {0.0, own};
                climb(phase, score, candidate, step, result);
            }
            std::stable_sort(kept.begin(), kept.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
            if (step < kLastStep) break;
            kept.resize(std::min(kept.size(), std::max<std::size_t>(6, kept.size() * 2 / 3)));
        }
        next = 0.0;
        for (const auto& candidate : kept) {
            double apart = 0.0;
            for (std::size_t i = 0; i < candidate.factors.size(); ++i)
                apart = std::max(apart, std::abs(candidate.factors[i] - kept.front().factors[i]));
            if (apart > kOther) next = std::max(next, candidate.score);
        }
        return kept.front();
    }

    // What to write for the cell found, or nothing and the reason in `result`.
    std::vector<Change> search(CellSearchResult& result) {
        auto& phase = *main_;
        std::vector<double> shifts;
        const std::vector<double> own(phase.axes.size(), 1.0);
        Scorer first(patterns_, phase, 0.0);
        const double start = first(scale_of(phase, own), shifts, true);
        result.score_start = result.score = start;
        const auto keep = [&result](const char* reason) {
            result.reason = reason;
            return std::vector<Change>{};
        };
        if (start >= kGoodStart) {
            Candidate near{start, own};
            climb(phase, first, near, kNearStep, result);
            if (near.score < kClearlyBetter * start) return keep("start_agrees");
        }
        if (first_step(phase) == 0.0) return keep("too_large");
        double next = 0.0;
        std::vector<Candidate> seeds;
        auto best = best_of(phase, result, next, seeds);
        if (cancelled()) return {};
        seeds.push_back(best);
        double score = first(scale_of(phase, best.factors), shifts);
        if (score < kClearlyBetter * start) return keep("start_agrees");
        // The start is poor: with the reflections a smaller and a larger cell bring into the range, once more.
        for (const double factor : {1.0 + kRange, 1.0 - kRange}) {
            if (cancelled()) return {};
            Project trial(project_);
            for (auto& structure : trial.structures) {
                if (structure->name.value() != phase.structure->name.value()) continue;
                const auto lengths = lengths_of(*structure);
                for (const auto& axis : phase.axes)
                    for (const int length : axis) lengths[static_cast<std::size_t>(length)]->value = value_of(*lengths[static_cast<std::size_t>(length)]) * factor;
            }
            if (apply_relations(trial) && calculate(trial, result))
                collect(phase, trial, scale_of(phase, std::vector<double>(phase.axes.size(), factor)));
        }
        settle(phase);
        Scorer last(patterns_, phase, 0.0);
        result.score_start = last(scale_of(phase, own), shifts, true);
        best = best_of(phase, result, next, seeds);
        if (cancelled()) return {};
        const double swapped = swapped_score(phase, last, best);
        result.score = score = last(scale_of(phase, best.factors), shifts);
        if (score < kLeastScore || score < kStandsOut * next) return keep("no_agreement");
        if (score < kClearlyBetter * result.score_start) return keep("start_agrees");
        if (score < kClearlyBetter * swapped) return keep("axes_not_told_apart");
        // The best cell at the edge of what was scanned says only that a better one may lie beyond it.
        for (const double factor : best.factors)
            if (std::abs(factor - 1.0) > kRange - kEdge || std::abs(factor - best.factors.front()) > kSkewRange - kEdge)
                return keep("edge_of_range");
        // A wrong cell can agree with some of the peaks, above all where the atoms are not right yet. It leaves others alone.
        const Proof proof = proof_of(phase, scale_of(phase, best.factors), shifts);
        result.explained = proof.explained;
        result.by_chance = proof.by_chance;
        result.sure = proof.sure;
        result.peaks = proof.peaks;
        // With hardly more peaks than numbers to find, some cell always fits them.
        const auto zeros = std::count_if(patterns_.begin(), patterns_.end(), [](const Pattern& pattern) { return pattern.shifts; });
        if (proof.peaks < 2 * (phase.axes.size() + static_cast<std::size_t>(zeros)) + 2) return keep("few_peaks");
        if (proof.explained < kExplained) return keep("peaks_left_over");
        if (proof.sure < kAboveChance) return keep("no_better_than_chance");

        std::vector<Change> changes;
        const auto change = [&changes](Parameter& parameter, double value) {
            if (value != value_of(parameter)) changes.push_back({&parameter, value});
        };
        const auto scale = scale_of(phase, best.factors);
        const auto lengths = lengths_of(*phase.structure);
        for (std::size_t i = 0; i < 3; ++i) change(*lengths[i], value_of(*lengths[i]) * scale[i]);
        for (const auto& other : phases_) {
            const auto along = same_crystal(phase, other);
            const auto carried = lengths_of(*other.structure);
            // One whose own cell is held stays; one tied by a constraint follows through it.
            if (!along || !other.kept.empty()) continue;
            for (std::size_t i = 0; i < 3; ++i) change(*carried[i], value_of(*carried[i]) * scale[(*along)[i]]);
        }
        for (std::size_t i = 0; i < phase.parts.size(); ++i) {
            auto& pattern = patterns_[phase.parts[i].pattern];
            if (!pattern.shifts) continue;
            auto& offset = *pattern.experiment->instrument.calib_twotheta_offset;
            change(offset, value_of(offset) + shifts[i]);
        }
        return changes;
    }

    struct Proof {
        double explained = 1.0;
        double by_chance = 1.0;
        double sure = 0.0;
        std::size_t peaks = 0;
    };

    // The part of the strongest measured peaks, by their height, with an allowed reflection at the peak, whatever
    // its intensity: the main phase with its lengths times `scale`, the others as they are. The least over the patterns.
    // Where reflections are dense, any cell has one near most peaks: `by_chance` is the part of the measured points
    // between these peaks that have one, and `sure` how far the peaks are above it, for the pattern that says most.
    Proof proof_of(const Phase& main, const Scale& scale, const std::vector<double>& shifts) const {
        Proof proof;
        for (std::size_t i = 0; i < main.parts.size(); ++i) {
            const std::size_t index = main.parts[i].pattern;
            const auto& pattern = patterns_[index];
            std::vector<double> places;
            for (const auto& phase : phases_) {
                const Metric metric(*phase.structure, &phase == &main ? scale : Scale{1, 1, 1});
                for (std::size_t p = 0; p < phase.parts.size(); ++p) {
                    if (phase.parts[p].pattern != index) continue;
                    for (const auto& [hkl, reflection] : phase.found[p]) {
                        const double x = pattern.position(metric.spacing(hkl)) + reflection.correction;
                        if (!std::isfinite(x) || (pattern.tof && !(x > 0.0))) continue;
                        places.push_back(pattern.place(x) + shifts[i] / pattern.step);
                    }
                }
            }
            std::sort(places.begin(), places.end());
            const double window = std::max(1.0, kNearPeak * pattern.width);  // at least one step
            std::vector<std::pair<double, std::size_t>> tops;
            for (std::size_t k = 1; k + 1 < pattern.root.size(); ++k)
                if (pattern.root[k] > 0.0 && pattern.root[k] >= pattern.root[k - 1] && pattern.root[k] > pattern.root[k + 1])
                    tops.emplace_back(pattern.root[k], k);
            std::sort(tops.rbegin(), tops.rend());
            std::vector<double> asked;
            double all = 0.0, met = 0.0, squares = 0.0;
            for (const auto& [root, k] : tops) {
                const auto at = static_cast<double>(k);
                const double height = root * root;
                if (asked.size() == kPeaks || height < kPeak * tops.front().first * tops.front().first) break;
                // A lesser top beside a higher one is its flank.
                const auto beside = [&](double other) { return std::abs(other - at) <= 2.0 * pattern.width; };
                if (std::any_of(asked.begin(), asked.end(), beside)) continue;
                asked.push_back(at);
                all += height;
                squares += height * height;
                const auto near = std::lower_bound(places.begin(), places.end(), at - window);
                if (near != places.end() && *near <= at + window) met += height;
            }
            proof.peaks += asked.size();
            if (asked.empty()) continue;
            proof.explained = std::min(proof.explained, met / all);
            const auto [low, high] = std::minmax_element(asked.begin(), asked.end());
            const auto last = std::min(pattern.measured.size(), static_cast<std::size_t>(*high + pattern.width) + 1);
            std::size_t points = 0, near = 0;
            auto place = places.begin();
            for (auto k = static_cast<std::size_t>(std::max(0.0, *low - pattern.width)); k < last; ++k) {
                if (!pattern.measured[k]) continue;
                const auto at = static_cast<double>(k);
                while (place != places.end() && *place < at - window) ++place;
                ++points;
                if (place != places.end() && *place <= at + window) ++near;
            }
            const double share = points == 0 ? 1.0 : static_cast<double>(near) / static_cast<double>(points);
            const double spread = std::sqrt(share * (1.0 - share) * squares) / all;
            const double sure = spread > 0.0 ? (met / all - share) / spread : 0.0;
            if (sure > proof.sure) {
                proof.sure = sure;
                proof.by_chance = share;
            }
        }
        return proof;
    }

    // The best score of `found` with two free lengths swapped that are nearly equal, in the project or there; 0 without any.
    static double swapped_score(const Phase& phase, Scorer& score, const Candidate& found) {
        const auto lengths = lengths_of(*phase.structure);
        double best = 0.0;
        std::vector<double> shifts;
        for (std::size_t i = 0; i < phase.axes.size(); ++i)
            for (std::size_t j = i + 1; j < phase.axes.size(); ++j) {
                const double a = value_of(*lengths[static_cast<std::size_t>(phase.axes[i].front())]);
                const double b = value_of(*lengths[static_cast<std::size_t>(phase.axes[j].front())]);
                const double after = a * found.factors[i] / (b * found.factors[j]);
                if (std::abs(a / b - 1.0) > kLikeAxes && std::abs(after - 1.0) > kLikeAxes) continue;
                auto factors = found.factors;
                factors[i] = b * found.factors[j] / a;
                factors[j] = a * found.factors[i] / b;
                best = std::max(best, score(scale_of(phase, factors), shifts));
            }
        return best;
    }

    // The length of `phase` each length of `other` is a whole multiple of, when `other` is a magnetic phase of its own
    // in the same crystal.
    static std::optional<std::array<std::size_t, 3>> same_crystal(const Phase& phase, const Phase& other) {
        if (&phase == &other || !structure_magnetic(*other.structure)) return std::nullopt;
        const auto lengths = lengths_of(*phase.structure), own = lengths_of(*other.structure);
        std::array<std::size_t, 3> along{3, 3, 3};
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t step = 0; step < 3 && along[i] == 3; ++step) {
                const std::size_t j = (i + step) % 3;  // its own axis first
                const double ratio = value_of(*own[i]) / value_of(*lengths[j]);
                if (std::lround(ratio) >= 1 && std::abs(ratio / std::round(ratio) - 1.0) < kMultiple) along[i] = j;
            }
        if (std::find(along.begin(), along.end(), std::size_t{3}) != along.end()) return std::nullopt;
        return along;
    }

    Project& project_;
    const CellSearchOptions& options_;
    std::vector<Pattern> patterns_;
    std::vector<Phase> phases_;
    Phase* main_ = nullptr;  // the only one that is searched
};

}  // namespace

CellSearchResult search_cell(Project& project, const CellSearchOptions& options) {
    CellSearchResult result;
    const auto begin = std::chrono::steady_clock::now();
    // The search works on a copy: one that finds nothing, is stopped or fails leaves values, uncertainties and marks alone.
    Project copy(project);
    (void)apply_relations(copy);  // a length typed by hand may not have reached those tied to it yet
    Search(copy, options).run(result);
    if (!result.changes.empty()) {
        std::map<std::string, Parameter*> parameters;
        for (const auto& entry : parameter_entries(project)) parameters[entry.path] = entry.parameter;
        for (const auto& change : result.changes) parameters.at(change.path)->value = change.value;
        (void)apply_relations(project);
    }
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    return result;
}

void undo_cell_search(Project& project, const CellSearchResult& result) {
    std::map<std::string, Parameter*> parameters;
    for (const auto& entry : parameter_entries(project)) parameters[entry.path] = entry.parameter;
    for (auto change = result.changes.rbegin(); change != result.changes.rend(); ++change)
        if (const auto found = parameters.find(change->path); found != parameters.end()) found->second->value = change->start;
    (void)apply_relations(project);
}

}  // namespace edi
