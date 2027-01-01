// SPDX-License-Identifier: BSD-3-Clause
#include "scan_layer.hpp"

#include <QColor>
#if EDI_UI_INSTRUMENTATION
#include <QCryptographicHash>
#endif
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QQuickWindow>
#include <QSGRectangleNode>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include "edi/data_load.hpp"
#include "edi/palette.hpp"
#include "edi/presentation.hpp"
#include "edi/scan_views.hpp"
#include "ui_probe.hpp"

namespace edi_app {

namespace {

edi::YScale scale_of(const QString& scale) {
    return scale == QLatin1String("log")    ? edi::YScale::Log10
           : scale == QLatin1String("sqrt") ? edi::YScale::Sqrt
                                            : edi::YScale::Linear;
}

// Whether no fit takes a pattern's point.
bool left_out(const ScanViewModel::Pattern& pattern, std::size_t i) { return i < pattern.out.size() && pattern.out[i] != 0; }

// A point's value as the views draw it: less the pattern's background there when subtracting and it has one.
double drawn_value(const ScanViewModel::Pattern& pattern, std::size_t i, bool subtract) {
    if (subtract && i < pattern.background.size() && std::isfinite(pattern.background[i])) {
        return pattern.intensity[i] - pattern.background[i];
    }
    return pattern.intensity[i];
}

// A pattern's line as the views draw, measure and read it. With only the included range (the owner, 2026-10-22), an
// excluded point is taken out and a break goes where an excluded region parts two of the others, so no line or pixel joins
// across it and no fitted point is lost to it; otherwise, every point, each at its own place in the pattern.
edi::ScanLine drawn_line(const ScanViewModel::Pattern& pattern, bool included_only, bool subtract) {
    std::vector<double> values(pattern.intensity.size());
    for (std::size_t i = 0; i < values.size(); ++i) values[i] = drawn_value(pattern, i, subtract);
    return edi::scan_line(pattern.shown, values, pattern.out, pattern.breaks, included_only);
}

// The line a hover reads with only the included range: parted at every point no fit takes. The drawn one runs on past a
// few unmeasured points (edi::line_gaps), where there is no intensity to tell.
edi::ScanLine read_line(const ScanViewModel::Pattern& pattern, bool subtract) {
    std::vector<double> values(pattern.intensity.size());
    for (std::size_t i = 0; i < values.size(); ++i) values[i] = drawn_value(pattern, i, subtract);
    return edi::scan_line(pattern.shown, values, pattern.out,
                          edi::line_breaks(pattern.x, pattern.out, pattern.excluded), true);
}

}  // namespace

ScanLayer::ScanLayer(QQuickItem* parent)
    : QQuickPaintedItem(parent), lines_(new ScanLines(this)), top_(new ScanLines(lines_)) {
    legend_ = new ChartLegendModel(this);
    setAntialiasing(true);
    lines_->setVisible(false);
    top_->setVisible(false);
    // Rendered on the render thread, while the GUI thread waits: the count is atomic and its signal goes to the GUI
    // thread.
    connect(
        lines_, &ScanLines::rendered, this,
        [this] {
#if EDI_UI_INSTRUMENTATION
            // The GPU node's payload revisions must still match the reductions submitted to its buffers.
            if (ui_trace_tab_payloads() && lines_on_gpu() && lines_order_ == drawn_datasets_ &&
                lines_fed_generations_.size() == lines_order_.size()) {
                const bool current = std::equal(lines_order_.begin(), lines_order_.end(), lines_fed_generations_.begin(),
                    [this](std::size_t dataset, std::uint64_t generation) {
                        return dataset < reductions_.size() && reductions_[dataset].generation == generation;
                    });
                trace_consumed_payload_ = current ? traceReductionPayload() : QJsonObject();
            }
#endif
            ++redraws_;
            QMetaObject::invokeMethod(this, &ScanLayer::redrawCountChanged, Qt::QueuedConnection);
        },
        Qt::DirectConnection);
    // The labels shown follow the rows, the axis range, the plot's height and the current dataset.
    for (const auto changed : {&ScanLayer::placementChanged, &ScanLayer::yMinChanged, &ScanLayer::yMaxChanged,
                               &ScanLayer::currentChanged, &ScanLayer::modeChanged, &ScanLayer::modelChanged, &ScanLayer::activeChanged}) {
        connect(this, changed, this, &ScanLayer::labelsMoved);
    }
    connect(this, &QQuickItem::heightChanged, this, &ScanLayer::labelsMoved);
}

void ScanLayer::labelsMoved() {
    // Stale at once, so a read is always current; chosen again and announced once per event-loop turn, and only
    // when the choice changed. A followed fit moves the current row, the placement and both axis ends for each
    // point, and announcing each of them re-bound every label several times per point.
    // The baseline is what subscribers were last told (announceLabels), never the read cache: a getter may have
    // refreshed the cache since, without anyone being told.
    shown_labels_stale_ = true;
    if (labels_pending_) return;
    labels_pending_ = true;
    QMetaObject::invokeMethod(this, &ScanLayer::announceLabels, Qt::QueuedConnection);
}

void ScanLayer::announceLabels() {
    labels_pending_ = false;
    const QPointer<ScanLayer> self(this);
    if (shownLabels() != announced_labels_) {
        announced_labels_ = shown_labels_;
        emit shownLabelsChanged();
        if (!self) return;
    }
    if (labelled_datasets_ != announced_datasets_) {
        announced_datasets_ = labelled_datasets_;
        emit labelledDatasetsChanged();
    }
}

void ScanLayer::setLabelled(bool labelled) {
    if (labelled != labelled_) {
        labelled_ = labelled;
        emit labelledChanged();
        labelsMoved();
    }
}

void ScanLayer::setDisabledColour(const QColor& colour) {
    assign(disabled_colour_, colour, &ScanLayer::disabledColourChanged);
    syncLegend();
}

void ScanLayer::setCurrentColour(const QColor& colour) {
    if (colour == current_colour_) return;
    current_colour_ = colour;
    emit currentColourChanged();
    syncLegend();
    redraw();
}

// Highlighting, the other Stacked lines recede (the owner, 2026-10-27): the disabled colour halfway to the plot's
// background, opaque so a line crossing itself stays even, and half as wide as the shown line, at least 0.75 px.
QColor ScanLayer::recededColour() const { return blendedColour(disabled_colour_, 0.5); }

double ScanLayer::recededWidth(double width) { return std::max(0.75, width / 2.0); }

bool ScanLayer::hiddenAt(std::size_t dataset) const {
    return std::find(hidden_.begin(), hidden_.end(), static_cast<int>(dataset)) != hidden_.end();
}

void ScanLayer::toggleHidden(int dataset) {
    if (dataset < 0) {
        return;
    }
    const auto found = std::find(hidden_.begin(), hidden_.end(), dataset);
    if (found != hidden_.end()) {
        hidden_.erase(found);
    } else {
        hidden_.push_back(dataset);
    }
    syncLegend();
    redraw();
}

void ScanLayer::syncLegend() {
    if (deferred()) return;
    const int count = model_ ? model_->count() : 0;
    std::vector<int> listed;
    if (count <= kFullLegend) {
        listed.resize(static_cast<std::size_t>(count));
        std::iota(listed.begin(), listed.end(), 0);
    } else {
        listed = {0};
        if (current_ > 0 && current_ < count - 1) {
            listed.push_back(current_);
        }
        listed.push_back(count - 1);
    }
    QList<ChartLegendModel::Entry> entries;
    for (const int dataset : listed) {
        // Highlighting, the shown pattern keeps its colour and every other is disabled-coloured; not highlighting, all
        // keep their colours and the shown one is named in bold (the owner, 2026-10-27).
        ChartLegendModel::Entry entry;
        entry.label = model_->rowText(dataset);
        entry.color = highlight_ && dataset != current_ ? disabled_colour_ : colourOf(dataset);
        entry.mark = QStringLiteral("line");
        entry.markWidth = 2.0;
        entry.selected = !highlight_ && dataset == current_;
        entry.key = QString::number(dataset);
        entry.hidden = hiddenAt(static_cast<std::size_t>(dataset));
        entries.append(entry);
    }
    if (static_cast<int>(listed.size()) < count) {
        ChartLegendModel::Entry more;
        more.label = tr("+ %1 more").arg(count - static_cast<int>(listed.size()));
        more.color = dark_ ? QColor(0x99, 0x99, 0x99) : QColor(0x8A, 0x93, 0xA0);
        entries.append(more);
    }
    legend_->setEntries(entries);
}

void ScanLayer::setLabelGap(double gap) {
    if (gap != label_gap_) {
        label_gap_ = gap;
        emit labelGapChanged();
        labelsMoved();
    }
}

QList<bool> ScanLayer::shownLabels() const {
    if (!shown_labels_stale_) {
        return shown_labels_;
    }
    shown_labels_stale_ = false;
    shown_labels_.clear();
    labelled_datasets_.clear();
    const int count = model_ ? model_->count() : 0;
    if (!active_ || !labelled_ || count == 0 || !(pattern_height_ > 0.0) || !(y_max_ > y_min_) || height() <= 0.0) {
        return shown_labels_;
    }
    // Each row inside the axis range at its pixel row from the top, top first.
    struct Placed {
        int index;
        double px;
    };
    std::vector<Placed> placed;
    std::vector<bool> shown(static_cast<std::size_t>(count), false);
    const auto curves = mode_ == QLatin1String("stacked") ? drawingRows() : std::vector<std::size_t>{};
    for (int i = 0; i < count; ++i) {
        if (mode_ == QLatin1String("stacked") && std::find(curves.begin(), curves.end(), static_cast<std::size_t>(i)) == curves.end()) continue;
        const double at = rowOf(i);
        if (std::isfinite(at) && at >= y_min_ && at <= y_max_) {
            placed.push_back({i, (y_max_ - at) / (y_max_ - y_min_) * height()});
        }
    }
    std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.px < b.px; });
    // The smallest stride through the rows, in order, that keeps neighbouring labels a label's height apart.
    const auto apart = [&placed, this](std::size_t k) {
        for (std::size_t n = k; n < placed.size(); n += k) {
            if (placed[n].px - placed[n - k].px < label_gap_) {
                return false;
            }
        }
        return true;
    };
    std::size_t stride = 1;
    while (stride < placed.size() && !apart(stride)) {
        ++stride;
    }
    const auto current = std::find_if(placed.begin(), placed.end(), [this](const Placed& row) { return row.index == current_; });
    for (std::size_t n = 0; n < placed.size(); n += stride) {
        if (current == placed.end() || std::abs(placed[n].px - current->px) >= label_gap_ || placed[n].index == current_) {
            shown[static_cast<std::size_t>(placed[n].index)] = true;
        }
    }
    if (current != placed.end()) {
        shown[static_cast<std::size_t>(current_)] = true;
    }
    shown_labels_.reserve(count);
    for (std::size_t row = 0; row < shown.size(); ++row) {
        shown_labels_.append(shown[row]);
        if (shown[row]) labelled_datasets_.append(static_cast<int>(row));
    }
    return shown_labels_;
}

// A view gone asks for nothing more.
ScanLayer::~ScanLayer() {
    if (model_) {
        model_->request(this, {});
        model_->setShown(this, false);
    }
}

void ScanLayer::setModel(ScanViewModel* model) {
    if (model == model_) {
        return;
    }
    if (model_) {
        disconnect(model_, nullptr, this, nullptr);
        model_->request(this, {});
        model_->setShown(this, false);
    }
    model_ = model;
#if EDI_UI_INSTRUMENTATION
    trace_accepted_payload_ = {};
    trace_consumed_payload_ = {};
#endif
    if (model_) model_->setShown(this, active_);
    reductions_.clear();
    lines_fed_generations_.clear();
    map_rows_.clear();
    map_pixels_.clear();
    measured_for_.reset();
    measured_ranges_.clear();
    if (model_) {
        connect(model_, &ScanViewModel::rowTextsChanged, this, &ScanLayer::syncLegend);
        connect(model_, &ScanViewModel::revisionChanged, this, [this] {
            if (deferred()) return;
            measure();
            place();
            recolour();
            redraw();
        });
    }
    measure();
    place();
    recolour();
    emit modelChanged();
    ++reduction_changes_;
    emit drawnRevisionChanged();
    redraw();
}

void ScanLayer::setMode(const QString& mode) {
    assign(mode_, mode, &ScanLayer::modeChanged);
    showLines();
    if (!deferred()) {
        update();  // the painted image clears when the lines move to the GPU
    }
}
bool ScanLayer::fitsShownRange() const { return mode_ == QLatin1String("stacked") && spacing_ >= 1.0; }

void ScanLayer::setXMin(double value) {
    if (value != x_min_) {
        x_min_ = value;
        if (fitsShownRange()) {
            measure();
        }
        emit xMinChanged();
        redraw();
    }
}

void ScanLayer::setXMax(double value) {
    if (value != x_max_) {
        x_max_ = value;
        if (fitsShownRange()) {
            measure();
        }
        emit xMaxChanged();
        redraw();
    }
}
// The rows Stacked draws, and the count its caption shows, follow the y range too: a zoom, a pan or a reset of it
// shows other rows (the owner, 2026-11-17).
void ScanLayer::setYMin(double value) {
    assign(y_min_, value, &ScanLayer::yMinChanged);
    syncDrawnRows();
}
void ScanLayer::setYMax(double value) {
    assign(y_max_, value, &ScanLayer::yMaxChanged);
    syncDrawnRows();
}

void ScanLayer::syncDrawnRows() {
    if (mode_ != QLatin1String("stacked")) {
        return;
    }
    const auto drawn = drawingRows();
    if (drawn != drawn_datasets_) {
        const bool count_changed = drawn.size() != drawn_datasets_.size();
        drawn_datasets_ = drawn;
        emit drawingRowsChanged();
        if (count_changed) emit drawnDatasetCountChanged();
        update();
    }
}
void ScanLayer::setColourScheme(const QString& scheme) {
    assign(colour_scheme_, scheme, &ScanLayer::colourSchemeChanged);
    recolour();
}
void ScanLayer::setColourMap(const QString& map) { assign(colour_map_, map, &ScanLayer::colourMapChanged); }
void ScanLayer::setBackground(const QColor& colour) {
    assign(background_, colour, &ScanLayer::backgroundChanged);
    recolour();
}
void ScanLayer::setSmoothRows(bool smooth) { assign(smooth_rows_, smooth, &ScanLayer::smoothRowsChanged); }
void ScanLayer::setReversed(bool reversed) { assign(reversed_, reversed, &ScanLayer::reversedChanged); }
void ScanLayer::setStackedReversed(bool reversed) {
    assign(stacked_reversed_, reversed, &ScanLayer::stackedReversedChanged);
    recolour();
}
void ScanLayer::setDark(bool dark) {
    assign(dark_, dark, &ScanLayer::darkChanged);
    recolour();
}
void ScanLayer::setIncludedOnly(bool on) {
    if (on != included_only_) {
        included_only_ = on;
        measure();  // the intensity range leaves the excluded points out, or takes them back
        emit includedOnlyChanged();
        redraw();
    }
}

void ScanLayer::setPositions(const QList<int>& positions) {
    assign(positions_, positions, &ScanLayer::positionsChanged);
    recolour();
}

void ScanLayer::setTakenPositions(const QList<int>& positions) {
    assign(taken_positions_, positions, &ScanLayer::takenPositionsChanged);
    recolour();
}

void ScanLayer::setSubtractBackground(bool on) {
    if (on != subtract_background_) {
        subtract_background_ = on;
        measure();  // every pattern's own range and the intensity's ends move with it
        emit subtractBackgroundChanged();
        redraw();
    }
}

// The shown dataset is drawn again only while it is highlighted.
void ScanLayer::setCurrent(int dataset) {
    if (dataset != current_) {
        current_ = dataset;
        emit currentChanged();
        syncLegend();
        if (highlight_ || mode_ == QLatin1String("stacked")) {
            redraw();
        }
    }
}

void ScanLayer::setHighlight(bool on) {
    assign(highlight_, on, &ScanLayer::highlightChanged);
    syncLegend();
}
void ScanLayer::setFaded(double opacity) { assign(faded_, std::clamp(opacity, 0.0, 1.0), &ScanLayer::fadedChanged); }

void ScanLayer::setBusy(bool busy) {
    if (busy != busy_) {
        busy_ = busy;
        emit busyChanged();
    }
}

void ScanLayer::setActive(bool active) {
    if (active != active_) {
        active_ = active;
        emit activeChanged();
        lines_->setActive(active_);
        top_->setActive(active_);
        // A hidden view asks for nothing: its rows are read only while it shows (the owner, 2026-11-21). Shown again,
        // its next polish asks for what it then draws.
        if (model_) {
            model_->setShown(this, active_);
            if (!active_) {
                model_->request(this, {});
            } else {
                polish();
            }
        }
        if (active_ && stale_) {
            measure();
            place();
            recolour();
            syncLegend();
            update();  // the painted image too: a renderer chosen while hidden may need it cleared
            redraw();
        }
    }
}

int ScanLayer::highlighted() const {
    return highlight_ && current_ >= 0 && static_cast<std::size_t>(current_) < reductions_.size() &&
                   !hiddenAt(static_cast<std::size_t>(current_))
               ? current_
               : -1;
}

void ScanLayer::setGpu(bool on) {
    assign(gpu_, on, &ScanLayer::gpuChanged);
    showLines();
    if (!deferred()) {
        update();  // the painted image clears when the lines move to the GPU
    }
}

void ScanLayer::setSpacing(double spacing) {
    assign(spacing_, std::clamp(spacing, 0.0, 1.0), &ScanLayer::spacingChanged);
    measure();  // Separate spans each pattern over the range shown
    place();
}

void ScanLayer::setEdgeMargin(double pixels) {
    if (edge_margin_ == pixels) return;
    edge_margin_ = pixels;
    emit edgeMarginChanged();
    place();
}

void ScanLayer::setScale(const QString& scale) {
    if (scale != scale_) {
        scale_ = scale;
        measure();
        emit scaleChanged();
        redraw();
    }
}

void ScanLayer::geometryChange(const QRectF& next, const QRectF& previous) {
    QQuickPaintedItem::geometryChange(next, previous);
    lines_->setSize(next.size());
    top_->setSize(next.size());  // a child of the lines, over them at the same place
    // The margin is pixels on the plot's height, so a new height places the stack again.
    if (next.height() != previous.height()) place();
    redraw();
}

bool ScanLayer::deferred() {
    if (!active_) {
        stale_ = true;
    }
    return !active_;
}

void ScanLayer::showLines() {
    lines_->setVisible(lines_on_gpu());
    top_->setVisible(lines_on_gpu() && highlighted() >= 0);
}

void ScanLayer::redraw() {
    if (deferred()) {
        return;
    }
    stale_ = false;
    polish();
    if (!lines_on_gpu()) {
        update();
    }
}

const std::vector<bool>& ScanLayer::mapDemand() {
    const std::size_t count = model_ ? model_->patterns().size() : 0;
    map_demand_.assign(count, false);
    if (!model_) return map_demand_;
    const int pixels = std::max(1, static_cast<int>(std::ceil(height())));
    if (map_rows_ != model_->rows() || map_low_ != y_min_ || map_high_ != y_max_ ||
        map_pixels_.size() != static_cast<std::size_t>(pixels) || map_smooth_ != smooth_rows_) {
        map_rows_ = model_->rows();
        map_low_ = y_min_;
        map_high_ = y_max_;
        map_smooth_ = smooth_rows_;
        map_pixels_ = map_pixel_rows(map_rows_, model_->spans(), y_min_, y_max_, pixels, smooth_rows_);
    }
    for (const auto& pixel : map_pixels_) {
        if (pixel.band != MapPixelRow::none && pixel.band < count) map_demand_[pixel.band] = true;
    }
    return map_demand_;
}

// Every read dataset's lowest and highest value on the y scale: the ends of the intensity the views spread, over its
// included points only while only the included range is shown (the owner, 2026-10-27). At Separate each stacked
// pattern spans its lowest to highest value in the x range shown, so its band stays filled as the zoom leaves its
// large peaks out (the owner, 2026-10-26); one with no point in the range spans all its points.
void ScanLayer::measure() {
    // A hidden view measures nothing: it is measured once when shown again (stale_).
    if (deferred()) return;
    constexpr double kInfinity = std::numeric_limits<double>::infinity();
    double low = kInfinity, high = -low;
    lows_.clear();
    highs_.clear();
    if (model_) {
        const edi::YScale scale = scale_of(scale_);
        const bool visible_only = fitsShownRange();
        const double from = std::min(x_min_, x_max_), to = std::max(x_min_, x_max_);
        const RangeKey key{scale_, included_only_, subtract_background_, visible_only,
                           visible_only ? from : 0.0, visible_only ? to : 0.0};
        if (!measured_for_ || !(*measured_for_ == key)) {
            measured_ranges_.clear();
            measured_for_ = key;
        }
        const auto& patterns = model_->patterns();
        measured_ranges_.resize(patterns.size());
        // Over what this view draws only (ADR-0102 rule 6): the Map's pixel rows' datasets, Stacked's drawn curves. A
        // row loaded for another view or an earlier zoom is neither scanned nor counted: it would otherwise darken
        // every colour of the Map, and scanning it costs what the view does not show.
        const bool map = mode_ == QLatin1String("map");
        if (map) {
            measured_demand_ = mapDemand();
        } else {
            measured_demand_.assign(patterns.size(), false);
            for (const auto set : drawn_datasets_)
                if (set < measured_demand_.size()) measured_demand_[set] = true;
        }
        for (std::size_t dataset = 0; dataset < patterns.size(); ++dataset) {
            const auto& pattern = patterns[dataset];
            auto& range = measured_ranges_[dataset];
            if (!(dataset < measured_demand_.size() && measured_demand_[dataset])) {
                lows_.push_back(kInfinity);
                highs_.push_back(-kInfinity);
                continue;
            }
            if (range.generation != pattern.generation) {
                range = Range{};
                range.generation = pattern.generation;
                const edi::ScanLine drawn = drawn_line(pattern, included_only_, subtract_background_);
                for (std::size_t i = 0; i < drawn.x.size(); ++i) {
                    const double shown = edi::to_display(drawn.intensity[i], scale);
                    const double x = drawn.x[i];
                    // A point with no place on the axis shown is not drawn, so it sets no colour and no height.
                    if (!std::isfinite(shown) || !std::isfinite(x)) {
                        continue;
                    }
                    range.low = std::min(range.low, shown);
                    range.high = std::max(range.high, shown);
                    if (visible_only && x >= from && x <= to) {
                        range.seen_low = std::min(range.seen_low, shown);
                        range.seen_high = std::max(range.seen_high, shown);
                    }
                }
            }
            const bool seen = range.seen_high >= range.seen_low;
            lows_.push_back(seen ? range.seen_low : range.low);
            highs_.push_back(seen ? range.seen_high : range.high);
            low = std::min(low, range.low);
            high = std::max(high, range.high);
        }
    }
    if (!(high > low)) {
        low = 0.0;
        high = 1.0;
    }
    if (low != display_min_) {
        display_min_ = low;
        emit displayMinChanged();
    }
    if (high != display_max_) {
        display_max_ = high;
        emit displayMaxChanged();
    }
}

// The stacked baselines (edi ADR-0041 §4): the datasets in the order of their rows, each the spacing's height tall and
// the i-th at i steps (edi::stacked_placement on the plot's height, 1), so the stack fills the plot but for the margin
// kept clear at its bottom and top (edgeMargin).
void ScanLayer::place() {
    const std::vector<double> rows = model_ ? model_->rows() : std::vector<double>{};
    // The margin on the plot's height of 1: the pixels asked for, at most a tenth of the plot each side.
    const double margin = height() > 0.0 ? std::min(0.1, std::max(0.0, edge_margin_) / height()) : 0.0;
    if (placed_spacing_ == spacing_ && placed_margin_ == margin && placed_rows_ == rows) return;
    placed_rows_ = rows;
    placed_spacing_ = spacing_;
    placed_margin_ = margin;
    std::vector<std::size_t> order;
    for (std::size_t set = 0; set < rows.size(); ++set) {
        if (std::isfinite(rows[set])) {
            order.push_back(set);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&rows](std::size_t a, std::size_t b) { return rows[a] < rows[b]; });
    const double count = static_cast<double>(order.size());
    const edi::StackedPlacement placement = edi::stacked_placement(order.size(), 1.0, spacing_, margin);
    pattern_height_ = placement.height;
    baselines_.assign(rows.size(), std::numeric_limits<double>::quiet_NaN());
    for (std::size_t i = 0; i < order.size(); ++i) {
        // In this order a view that ends at a pattern's row holds the pattern.
        baselines_[order[i]] = placement.bottom + static_cast<double>(i) * placement.rise / count;
    }
    const double top = placement.bottom + std::max(0.0, count - 1.0) * placement.step + pattern_height_;
    if (top != stack_top_) {
        stack_top_ = top;
        emit stackTopChanged();
    }
    emit placementChanged();
    redraw();
}

std::vector<std::size_t> ScanLayer::drawingRows() const {
    return stacked_draw_rows(baselines_, pattern_height_, y_min_, y_max_, height(), current_, hidden_);
}

std::vector<edi::ScanRowSpan> ScanLayer::stackedSpans() const {
    // Each stacked pattern from its baseline to its top (place).
    std::vector<edi::ScanRowSpan> spans(baselines_.size());
    for (std::size_t set = 0; set < baselines_.size(); ++set) {
        spans[set].low = baselines_[set];
        spans[set].high = baselines_[set] + pattern_height_;
    }
    return spans;
}

double ScanLayer::rowOf(int dataset) const {
    if (mode_ == QLatin1String("map")) {
        return model_ ? model_->rowOf(dataset) : std::numeric_limits<double>::quiet_NaN();
    }
    return dataset >= 0 && static_cast<std::size_t>(dataset) < baselines_.size()
               ? baselines_[static_cast<std::size_t>(dataset)]
               : std::numeric_limits<double>::quiet_NaN();
}

int ScanLayer::datasetNear(double x, double y) const {
    if (!model_) {
        return -1;
    }
    if (mode_ == QLatin1String("map")) {
        return model_->datasetAt(y);
    }
    // The stacked line passing nearest to (x, y): what each dataset's line covers within a pixel either side of x, its
    // points there and its segments crossing there, read where they cross.
    const double column = (x - x_min_) / (x_max_ - x_min_) * width();
    const double from = column - 1.0, to = column + 1.0;
    int nearest = -1;
    double best = std::numeric_limits<double>::infinity();
    for (const auto set : drawn_datasets_) {
        const Reduction* const made = drawnReduction(set);
        if (made == nullptr) continue;
        const Reduction& reduction = *made;
        double low = std::numeric_limits<double>::infinity(), high = -low;
        const auto take = [&low, &high](double v) {
            low = std::min(low, v);
            high = std::max(high, v);
        };
        const auto cover = [&](const std::vector<float>& xs, const std::vector<float>& vs) {
            for (std::size_t k = 0; k < xs.size(); ++k) {
                const double xa = static_cast<double>(xs[k]), va = static_cast<double>(vs[k]);
                if (!std::isfinite(xa) || !std::isfinite(va)) {
                    continue;
                }
                if (xa >= from && xa <= to) {
                    take(va);
                }
                if (k + 1 == xs.size()) {
                    continue;
                }
                const double xb = static_cast<double>(xs[k + 1]), vb = static_cast<double>(vs[k + 1]);
                if (!std::isfinite(xb) || !std::isfinite(vb) || xb == xa) {
                    continue;
                }
                for (const double at : {from, to}) {
                    if (at > std::min(xa, xb) && at < std::max(xa, xb)) {
                        take(va + (vb - va) * (at - xa) / (xb - xa));
                    }
                }
            }
        };
        cover(reduction.x, reduction.v);
        cover(reduction.excluded_x, reduction.excluded_v);  // the dimmed stretches are drawn too
        if (!std::isfinite(low)) {
            continue;
        }
        const double y_low = stackedY(set, low), y_high = stackedY(set, high);
        const double distance = y < y_low ? y_low - y : y > y_high ? y - y_high : 0.0;
        if (std::isfinite(distance) && distance < best) {
            best = distance;
            nearest = static_cast<int>(set);
        }
    }
    return nearest;
}

double ScanLayer::stackedY(std::size_t dataset, double value) const {
    if (dataset >= baselines_.size() || dataset >= lows_.size()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const double span = highs_[dataset] - lows_[dataset];
    return baselines_[dataset] + (span > 0.0 ? (value - lows_[dataset]) / span : 0.0) * pattern_height_;
}

ScanLayer::ReductionKey ScanLayer::reductionKey() const {
    // The Stacked lines at the screen's device pixels, so a high-DPI screen gets its full resolution; the Map's pixel
    // columns are the item's own.
    const double ratio = mode_ == QLatin1String("map") || window() == nullptr ? 1.0 : window()->effectiveDevicePixelRatio();
    return {x_min_, x_max_, std::max(1, static_cast<int>(std::ceil(width() * ratio))), included_only_,
            subtract_background_, static_cast<int>(scale_of(scale_))};
}

const ScanLayer::Reduction* ScanLayer::drawnReduction(std::size_t dataset) const {
    if (!model_ || dataset >= reductions_.size() || dataset >= model_->patterns().size()) return nullptr;
    if (reduced_mode_ != mode_ || !(reduced_for_ == reductionKey())) return nullptr;
    const Reduction& made = reductions_[dataset];
    return made.generation != 0 && made.generation == model_->patterns()[dataset].generation ? &made : nullptr;
}

// Each dataset's reduction for the range shown at the plot's pixel columns (device pixels for the Stacked lines), made
// again only for a dataset whose points changed, or for every dataset when what they all depend on changed.
void ScanLayer::reduce() {
    if (!model_) {
        reductions_.clear();
        return;
    }
    // No size yet (a first show before the plot is laid out): nothing is drawn, so nothing is asked for.
    if (width() <= 0.0 || height() <= 0.0) {
        model_->request(this, {});
        return;
    }
    const std::vector<ScanViewModel::Pattern>& patterns = model_->patterns();
    std::vector<bool> needed(patterns.size(), false);
    if (mode_ == QLatin1String("stacked")) {
        const auto drawn = drawingRows();
        if (drawn != drawn_datasets_) {
            const bool count_changed = drawn.size() != drawn_datasets_.size();
            drawn_datasets_ = drawn;
            emit drawingRowsChanged();
            if (count_changed) emit drawnDatasetCountChanged();
        }
        for (const auto set : drawn_datasets_) needed[set] = true;
        // The ranges follow the curves drawn, whoever installed them (a scroll's syncDrawnRows included): measured
        // again whenever the drawn set is not the one last measured.
        if (needed != measured_demand_) measure();
    } else {
        // Each pixel row's own dataset; a smooth edge's neighbour only when it is some pixel row's own dataset too.
        // Any other neighbour is left out whatever is loaded, so the colours depend on the view alone, never on rows
        // an earlier zoom or the Stacked view happened to read. The colour range follows the same demand.
        needed = mapDemand();
        if (needed != measured_demand_) measure();
    }
    // Only what is shown is read (the owner, 2026-11-21): Stacked's curves top down; Map's one dataset per pixel row,
    // top down. A smooth edge's neighbour that is no pixel row's own dataset is never read and never used (above):
    // that row keeps its own colour.
    std::vector<std::size_t> shown;
    if (mode_ == QLatin1String("stacked")) {
        shown = drawn_datasets_;
    } else {
        std::vector<bool> taken(patterns.size(), false);
        for (const auto& pixel : map_pixels_) {
            if (pixel.band < taken.size() && !taken[pixel.band]) {
                taken[pixel.band] = true;
                shown.push_back(pixel.band);
            }
        }
    }
    model_->request(this, std::move(shown));
    // Asking for other rows can move the x limits here and now, when they are read already: taken after it, so the
    // lines are worked out once, for the limits they are drawn with.
    const ReductionKey key = reductionKey();
    const int changes_before = reduction_changes_;
    if (!(key == reduced_for_) || reduced_mode_ != mode_) {
        reductions_.clear();
        ++reduction_changes_;
        lines_fed_generations_.clear();
        reduced_for_ = key;
        reduced_mode_ = mode_;
    }
    reductions_.resize(patterns.size());
    const edi::YScale scale = scale_of(scale_);
    const auto columns = static_cast<std::size_t>(key.columns);
    const double half_pixel = width() / static_cast<double>(columns) / 2.0;
    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    int built = 0;
    bool pending = false;  // a dataset this view draws whose rows have not arrived yet
    for (std::size_t set = 0; set < patterns.size(); ++set) {
        const ScanViewModel::Pattern& pattern = patterns[set];
        Reduction& reduction = reductions_[set];
        if (needed[set] && pattern.generation == 0) pending = true;
        if (!needed[set]) {
            if (reduction.generation != 0) {
                reduction = Reduction{};
                ++reduction_changes_;
            }
            continue;
        }
        if (reduction.generation == pattern.generation && reduction.generation != 0) {
            continue;
        }
        const bool had = !reduction.x.empty() || !reduction.v.empty();
        reduction = Reduction{pattern.generation, {}, {}};
        if (pattern.x.empty() || !(x_max_ > x_min_)) {
            reduction_changes_ += had ? 1 : 0;
            continue;
        }
        ++built;
        const edi::ScanLine drawn = drawn_line(pattern, included_only_, subtract_background_);
        if (mode_ == QLatin1String("map")) {
            const std::vector<float> values = edi::scan_pixel_values(drawn.x, drawn.intensity, x_min_, x_max_, columns);
            reduction.v.resize(values.size());
            for (std::size_t c = 0; c < values.size(); ++c) {
                reduction.v[c] = static_cast<float>(edi::to_display(static_cast<double>(values[c]), scale));
            }
            continue;
        }
        // The line through the points as it looks at the device pixels, so a narrow peak stays at its height whatever
        // the width and the line is as smooth as the pattern chart's (edi::scan_polyline). A stretch in an excluded
        // region is a break; with the excluded ranges shown it is drawn dimmed instead, as the pattern chart shows
        // excluded points (the owner, 2026-10-27), joined to the line on each side of it.
        const edi::ScanTrace trace = edi::scan_polyline(drawn.x, drawn.intensity, x_min_, x_max_, columns);
        reduction.x.reserve(trace.x.size());
        reduction.v.reserve(trace.x.size());
        const auto add = [](std::vector<float>& xs, std::vector<float>& vs, double x, double v) {
            xs.push_back(static_cast<float>(x));
            vs.push_back(static_cast<float>(v));
        };
        bool was_excluded = false;
        double last_x = kNaN, last_v = kNaN;
        for (std::size_t k = 0; k < trace.x.size(); ++k) {
            const double v = edi::to_display(static_cast<double>(trace.low[k]), scale);
            const double x = (trace.x[k] - x_min_) / (x_max_ - x_min_) * width();
            if (!std::isfinite(trace.x[k]) || !std::isfinite(v)) {
                add(reduction.x, reduction.v, kNaN, kNaN);
                add(reduction.excluded_x, reduction.excluded_v, kNaN, kNaN);
                was_excluded = false;
                last_x = kNaN;
                continue;
            }
            // With only the included range no excluded point is left to draw.
            const bool excluded = !included_only_ && left_out(pattern, trace.point[k]);
            if (excluded) {
                if (!was_excluded && std::isfinite(last_x)) {
                    add(reduction.excluded_x, reduction.excluded_v, last_x, last_v);
                }
                add(reduction.excluded_x, reduction.excluded_v, x, v);
                add(reduction.x, reduction.v, kNaN, kNaN);
            } else {
                if (was_excluded) {
                    add(reduction.excluded_x, reduction.excluded_v, x, v);
                    add(reduction.excluded_x, reduction.excluded_v, kNaN, kNaN);
                }
                // A point alone between two breaks is a line of one pixel: a line of one point draws nothing.
                const auto part = [&](std::size_t n) {
                    return !std::isfinite(trace.x[n]) || (!included_only_ && left_out(pattern, trace.point[n]));
                };
                if ((k == 0 || part(k - 1)) && (k + 1 == trace.x.size() || part(k + 1))) {
                    add(reduction.x, reduction.v, x - half_pixel, v);
                    add(reduction.x, reduction.v, x + half_pixel, v);
                } else {
                    add(reduction.x, reduction.v, x, v);
                }
            }
            was_excluded = excluded;
            last_x = x;
            last_v = v;
        }
    }
    if (built > 0) {
        trace_builds_ += built;
        reduction_changes_ += built;
        emit traceBuildCountChanged();
    }
    if (reduction_changes_ != changes_before) emit drawnRevisionChanged();
    // One completed drawing per view refresh, however many passes its rows took to arrive.
    partial_build_ = partial_build_ || built > 0;
    if (partial_build_ && !pending) {
        partial_build_ = false;
        ++trace_completed_builds_;
    }
}

void ScanLayer::noteUpload() {
    if (trace_uploaded_build_ == trace_completed_builds_) return;
    trace_uploaded_build_ = trace_completed_builds_;
    ++trace_uploads_;
}

void ScanLayer::recolour() {
    const int count = model_ ? model_->count() : 0;
    const auto joined = [](const QList<int>& values) {
        QStringList texts;
        for (const int value : values) {
            texts.append(QString::number(value));
        }
        return texts.join(QLatin1Char(','));
    };
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                            .arg(colour_scheme_, background_.name())
                            .arg(dark_)
                            .arg(stacked_reversed_)
                            .arg(count)
                            .arg(joined(positions_), joined(taken_positions_));
    if (key == coloured_for_) {
        return;
    }
    coloured_for_ = key;
    colours_.assign(static_cast<std::size_t>(count), QColor());
    // A palette's colours, each dataset at its position (ADR-0038), or a colour map's, a dataset at its place along
    // the scan between a tenth and nine tenths of the map, whose ends can be as dark or as light as a background.
    const std::string choice = colour_scheme_.toStdString();
    const std::vector<std::string>& maps = edi::scan_colour_map_names();
    const bool map = std::find(maps.begin(), maps.end(), choice) != maps.end();
    const std::vector<edi::ScanMapColour> table =
        map ? edi::scan_colour_table(choice, background_.name().toStdString(), dark_) : std::vector<edi::ScanMapColour>{};
    const auto size = static_cast<std::size_t>(count);
    const edi::ColourScheme scheme = edi::colour_scheme_or_default(choice);
    std::vector<std::size_t> taken;
    for (const int position : taken_positions_) {
        taken.push_back(static_cast<std::size_t>(std::max(position, 0)));
    }
    // A joint fit's experiments keep their own positions while each has one of the palette's colours; a scan's
    // datasets, and a joint fit past the palette, take the pattern set's colours (edi::pattern_set_colour, ADR-0084).
    std::size_t used = 0;
    for (const int position : positions_) {
        used = std::max(used, static_cast<std::size_t>(std::max(position, 0)) + 1);
    }
    const bool own = positions_.size() == count && used <= edi::kPaletteColourCount;
    // The set's colours worked out once, not per dataset (44 000 datasets each worked out the same two ends again).
    const std::vector<std::uint32_t> setColours = !map && !own ? edi::pattern_set_rgb(scheme, size, taken, dark_) : std::vector<std::uint32_t>{};
    for (std::size_t dataset = 0; dataset < size; ++dataset) {
        // Reversed, the last dataset takes the first colour.
        const std::size_t place = stacked_reversed_ ? size - 1 - dataset : dataset;
        if (!map) {
            colours_[dataset] = own ? QColor(QString::fromStdString(edi::figure_colour(
                                          scheme, static_cast<std::size_t>(std::max(positions_[static_cast<qsizetype>(place)], 0)), used, dark_)))
                                    : QColor::fromRgb(static_cast<QRgb>(setColours[place]));
            continue;
        }
        const double at = size > 1 ? static_cast<double>(place) / static_cast<double>(size - 1) : 1.0;
        const edi::ScanMapColour c = edi::scan_table_colour(table, 0.1 + 0.8 * at);
        colours_[dataset] = QColor(c.r, c.g, c.b);
    }
    ++colours_revision_;
    emit coloursRevisionChanged();
    syncLegend();
    redraw();
}

QColor ScanLayer::lineColour(int dataset, int top) const {
    // Every line at 75 % (the owner, 2026-10-27); highlighting, the shown one in full and the others receded.
    constexpr double kLineOpacity = 0.75;
    if (top >= 0) {
        return dataset == top ? colourOf(dataset) : recededColour();
    }
    return blendedColour(colourOf(dataset), kLineOpacity);
}

QColor ScanLayer::blendedColour(const QColor& colour, double keep) const {
    // Blended toward the background rather than made translucent: a line crossing itself, up and down a narrow peak,
    // stays one even colour, as the pattern chart's opaque lines do.
    const auto mix = [keep](float ink, float paper) {
        return keep * static_cast<double>(ink) + (1.0 - keep) * static_cast<double>(paper);
    };
    return QColor::fromRgbF(static_cast<float>(mix(colour.redF(), background_.redF())),
                            static_cast<float>(mix(colour.greenF(), background_.greenF())),
                            static_cast<float>(mix(colour.blueF(), background_.blueF())), 1.0F);
}

QColor ScanLayer::colourOf(int dataset) const {
    if (dataset < 0 || static_cast<std::size_t>(dataset) >= colours_.size()) {
        return {};
    }
    // Highlighted, a series' shown run takes its selected bank's colour, as a single fit's pattern does (the owner,
    // 2026-12-09).
    if (highlight_ && dataset == current_ && current_colour_.isValid() && current_colour_.alpha() > 0) {
        return current_colour_;
    }
    return colours_[static_cast<std::size_t>(dataset)];
}

bool ScanLayer::drawsDataset(int dataset) const {
    return dataset >= 0 && static_cast<std::size_t>(dataset) < measured_demand_.size() &&
           measured_demand_[static_cast<std::size_t>(dataset)];
}

double ScanLayer::valueAt(int dataset, double x) const {
    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    if (!model_ || dataset < 0 || static_cast<std::size_t>(dataset) >= model_->patterns().size() || !std::isfinite(x)) {
        return kNaN;
    }
    // The readout is what this view draws (ADR-0102 rule 6): a dataset it does not draw has no value here, whatever is
    // loaded (a click still selects it by its place).
    if (!drawsDataset(dataset)) return kNaN;
    if (!(x_max_ > x_min_) || width() <= 0.0 || x < x_min_ || x > x_max_) return kNaN;
    const ScanViewModel::Pattern& pattern = model_->patterns()[static_cast<std::size_t>(dataset)];
    if (mode_ == QLatin1String("map")) {
        // The pixel column's value, by the function that colours it.
        const edi::ScanLine drawn = included_only_ ? read_line(pattern, subtract_background_)
                                                   : drawn_line(pattern, false, subtract_background_);
        const auto columns = static_cast<std::size_t>(reductionKey().columns);
        const auto column = static_cast<std::size_t>((x - x_min_) / (x_max_ - x_min_) * static_cast<double>(columns));
        return static_cast<double>(edi::scan_pixel_values(drawn.x, drawn.intensity, x_min_, x_max_, columns)[std::min(columns - 1, column)]);
    }
    // The Stacked line's own segments as reduce() made them for the painter, on the y scale shown.
    const Reduction* const made = drawnReduction(static_cast<std::size_t>(dataset));
    if (made == nullptr) return kNaN;
    const Reduction& reduction = *made;
    const auto pixel_of = [&](double value) {
        return static_cast<double>(static_cast<float>((value - x_min_) / (x_max_ - x_min_) * width()));
    };
    const double at = pixel_of(x);
    if (included_only_) {
        // In a gap there is no value, but a point alone between two is drawn a pixel wide and answers over it.
        edi::ScanLine read = read_line(pattern, subtract_background_);
        std::transform(read.x.begin(), read.x.end(), read.x.begin(), pixel_of);
        if (!std::isfinite(edi::scan_line_value(read, at))) {
            double nearest = 0.5 * width() / static_cast<double>(reductionKey().columns), value = kNaN;
            for (std::size_t i = 0; i < read.x.size(); ++i) {
                const bool alone = (i == 0 || !std::isfinite(read.x[i - 1])) &&
                                   (i + 1 == read.x.size() || !std::isfinite(read.x[i + 1]));
                if (!alone || !(std::abs(read.x[i] - at) <= nearest)) continue;
                nearest = std::abs(read.x[i] - at);
                value = read.intensity[i];
            }
            return value;
        }
    }
    const auto on = [&](const std::vector<float>& xs, const std::vector<float>& vs) {
        return edi::scan_line_value({{xs.begin(), xs.end()}, {vs.begin(), vs.end()}}, at);
    };
    const double shown = on(reduction.x, reduction.v);
    return edi::from_display(std::isfinite(shown) ? shown : on(reduction.excluded_x, reduction.excluded_v), scale_of(scale_));
}

double ScanLayer::curveAt(int dataset, double x) const {
    if (mode_ == QLatin1String("map") || dataset < 0) {
        return rowOf(dataset);
    }
    return stackedY(static_cast<std::size_t>(dataset), edi::to_display(valueAt(dataset, x), scale_of(scale_)));
}

QString ScanLayer::intensityText(double value) const {
    return std::isfinite(value) ? QString::fromStdString(edi::measured_readout(value)) : QString();
}

QColor ScanLayer::mapColour(double t) const {
    const edi::ScanMapColour colour = edi::scan_table_colour(
        edi::scan_colour_table(colour_map_.toStdString(), background_.name().toStdString(), dark_), t);
    return QColor(colour.r, colour.g, colour.b, colour.a);
}

double ScanLayer::peakOf(int dataset) const {
    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    if (!model_ || dataset < 0 || static_cast<std::size_t>(dataset) >= model_->patterns().size() ||
        static_cast<std::size_t>(dataset) >= model_->rows().size()) {
        return kNaN;
    }
    if (!drawsDataset(dataset)) return kNaN;  // only what this view draws (ADR-0102 rule 6)
    const ScanViewModel::Pattern& pattern = model_->patterns()[static_cast<std::size_t>(dataset)];
    const edi::YScale scale = scale_of(scale_);
    // The line's highest point in the range shown: a point inside, or where the line joining two neighbouring points
    // crosses an edge of the range (the only part shown when no point is inside), as the line is drawn.
    // With only the included range, as drawn: nothing inside or across an excluded region.
    const edi::ScanLine drawn = drawn_line(pattern, included_only_, subtract_background_);
    const std::size_t points = drawn.x.size();
    const auto value_at = [&](std::size_t i) {
        return std::isfinite(drawn.x[i]) ? edi::to_display(drawn.intensity[i], scale) : kNaN;
    };
    const double lo = std::min(x_min_, x_max_), hi = std::max(x_min_, x_max_);
    double high = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < points; ++i) {
        const double x = drawn.x[i], value = value_at(i);
        if (x >= lo && x <= hi && std::isfinite(value)) {
            high = std::max(high, value);
        }
        if (i + 1 == points) {
            continue;
        }
        const double xb = drawn.x[i + 1], next = value_at(i + 1);
        if (!std::isfinite(value) || !std::isfinite(next) || x == xb) {
            continue;
        }
        for (const double edge : {lo, hi}) {
            if (edge > std::min(x, xb) && edge < std::max(x, xb)) {
                high = std::max(high, value + (next - value) * (edge - x) / (xb - x));
            }
        }
    }
    if (!std::isfinite(high)) {
        return kNaN;
    }
    return stackedY(static_cast<std::size_t>(dataset), high);
}

namespace {

// 1.5 px (the owner, 2026-10-27), narrowing toward 1 px where neighbouring rows are closer than 4.5 pixels, so the
// lines of a dense scan never merge.
double line_width(const std::vector<double>& rows, const std::vector<std::size_t>& order, double y_span, double height) {
    double step_px = std::numeric_limits<double>::infinity();
    for (std::size_t k = 1; k < order.size(); ++k) {
        const double gap = std::abs(rows[order[k - 1]] - rows[order[k]]) / y_span * height;
        if (gap > 0.0) {
            step_px = std::min(step_px, gap);
        }
    }
    return std::clamp(step_px / 3.0, 1.0, 1.5);
}

// The pattern chart's tint of an excluded region (edi::pattern_style_table's `excluded`).
QColor excluded_tint(bool dark) {
    QColor tint;
    for (const edi::SeriesStyle& style : edi::pattern_style_table()) {
        if (style.key == "excluded") {
            tint = QColor(QString::fromStdString(dark ? style.dark : style.light));
            tint.setAlphaF(static_cast<float>(style.opacity));
        }
    }
    return tint;
}

// The excluded ranges (edi ADR-0021 §4), each over its own dataset's row only (the owner, 2026-10-27), `spans` the Map's
// rows, on whole pixels so that two rows' bands meet without a line between them.
std::vector<QRect> excluded_bands(const ScanViewModel& model, const std::vector<edi::ScanRowSpan>& spans, double x_min,
                                  double x_max, double y_min, double y_max, int columns, int pixel_rows,
                                  const std::vector<bool>* demand) {
    const std::vector<ScanViewModel::Pattern>& patterns = model.patterns();
    const std::size_t count = std::min({patterns.size(), model.rows().size(), spans.size()});
    const auto px = [&](double x) { return (x - x_min) / (x_max - x_min) * columns; };
    const auto py = [&](double y) { return (y_max - y) / (y_max - y_min) * pixel_rows; };
    std::vector<QRect> bands;
    const auto band = [&](double a, double b, int top, int bottom) {
        const int left = std::clamp(static_cast<int>(std::lround(px(std::min(a, b)))), 0, columns);
        const int right = std::clamp(static_cast<int>(std::lround(px(std::max(a, b)))), 0, columns);
        if (right > left && bottom > top) {
            bands.emplace_back(left, top, right - left, bottom - top);
        }
    };
    for (std::size_t set = 0; set < count; ++set) {
        if (!std::isfinite(spans[set].low) || !std::isfinite(spans[set].high)) {
            continue;  // a dataset with no place
        }
        if (demand && !(set < demand->size() && (*demand)[set])) {
            continue;  // not drawn by this Map: its excluded ranges are not its to show
        }
        const int top = std::clamp(static_cast<int>(std::lround(py(spans[set].high))), 0, pixel_rows);
        const int bottom = std::clamp(static_cast<int>(std::lround(py(spans[set].low))), 0, pixel_rows);
        for (const auto& [a, b] : patterns[set].excluded_shown) {
            band(a, b, top, bottom);
        }
    }
    return bands;
}

}  // namespace

#if EDI_UI_INSTRUMENTATION
QJsonObject ScanLayer::traceReductionPayload() const {
    if (!model_ || width() <= 0.0 || height() <= 0.0) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    int demanded = 0, loaded = 0, covered = 0, failed = 0;
    const auto add_number = [&hash](const auto& value) {
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(&value), static_cast<qsizetype>(sizeof(value))));
    };
    const auto add_array = [&hash, &add_number](const std::vector<float>& values) {
        add_number(values.size());
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(values.data()),
                                    static_cast<qsizetype>(values.size() * sizeof(float))));
    };
    const auto add_dataset = [&](std::size_t set) {
        if (set >= reductions_.size()) return;
        ++demanded;
        if (model_->traceDatasetRead(set)) {
            ++loaded;
            if (model_->patterns()[set].x.empty()) ++failed;
        }
        const Reduction& reduction = reductions_[set];
        if (std::ranges::any_of(reduction.v, [](float value) { return std::isfinite(value); }) ||
            std::ranges::any_of(reduction.excluded_v, [](float value) { return std::isfinite(value); })) {
            ++covered;
        }
        add_number(set);
        add_array(reduction.x);
        add_array(reduction.v);
        add_array(reduction.excluded_x);
        add_array(reduction.excluded_v);
    };
    const bool map = mode_ == QLatin1String("map");
    add_number(map);
    if (map) {
        for (const auto& row : map_pixels_) {
            add_number(row.band);
            add_number(row.lower);
            add_number(row.upper);
            add_number(row.share);
        }
        for (std::size_t set = 0; set < map_demand_.size(); ++set) {
            if (map_demand_[set]) add_dataset(set);
        }
    } else {
        for (std::size_t set : drawn_datasets_) add_dataset(set);
    }
    return {{"count", covered}, {"demanded", demanded}, {"loaded", loaded}, {"covered", covered},
            {"failed", failed}, {"pending", demanded - loaded},
            {"digest", QString::fromLatin1(hash.result().toHex())}};
}
#endif

void ScanLayer::updatePolish() {
    lines_->setObjectName(objectName() + QStringLiteral(".gpuLines"));
    // A polish asked for while the view was shown can come after it is hidden.
    if (deferred()) {
        return;
    }
    reduce();
    showLines();
    if (lines_on_gpu() && model_) {
        feedLines();
    }
#if EDI_UI_INSTRUMENTATION
    if (ui_trace_tab_payloads()) trace_accepted_payload_ = traceReductionPayload();
#endif
}

// The stacked lines to the GPU: the reductions again only when one changed or the drawing order did; every frame the
// rows, the height and the colours, which the shader takes as they are, and the excluded bands.
void ScanLayer::feedLines() {
    const auto& order = drawn_datasets_;
    if (order != lines_order_ || lines_fed_generations_.size() != order.size()) {
        std::vector<ScanLines::Trace> traces;
        traces.reserve(order.size() * 2);
        lines_fed_generations_.clear();
        for (const std::size_t set : order) {
            traces.push_back({reductions_[set].x, reductions_[set].v});
            lines_fed_generations_.push_back(reductions_[set].generation);
        }
        for (const std::size_t set : order) {
            traces.push_back({reductions_[set].excluded_x, reductions_[set].excluded_v});
        }
        lines_->setTraces(std::move(traces));
        lines_order_ = order;
    } else if (reduction_changes_ != lines_fed_builds_) {
        for (std::size_t i = 0; i < order.size(); ++i) {
            const Reduction& reduction = reductions_[order[i]];
            if (lines_fed_generations_[i] == reduction.generation) continue;
            lines_->setTrace(i, {reduction.x, reduction.v});
            lines_->setTrace(i + order.size(), {reduction.excluded_x, reduction.excluded_v});
            lines_fed_generations_[i] = reduction.generation;
        }
    }
    lines_fed_builds_ = reduction_changes_;
    noteUpload();
    // A value v reaches H (v - low) / (high - low) above its baseline: the shader's row and lift, folded.
    // Highlighted, the shown dataset is drawn by the line over the others, which are faded.
    const int top = highlighted();
    const auto style_of = [this, top](std::size_t set) {
        const double span = highs_[set] - lows_[set];
        const double scaled = span > 0.0 ? pattern_height_ / span : 0.0;
        QColor colour = lineColour(static_cast<int>(set), top);
        if (top >= 0 && static_cast<int>(set) == top) {
            colour.setAlphaF(0.0F);  // drawn by the line over the others
        }
        return ScanLines::Style{baselines_[set] - (span > 0.0 ? lows_[set] : 0.0) * scaled, scaled, colour};
    };
    std::vector<ScanLines::Style> styles;
    styles.reserve(order.size() * 2);
    for (const std::size_t set : order) {
        styles.push_back(style_of(set));
    }
    for (const std::size_t set : order) {
        ScanLines::Style style = style_of(set);
        style.colour = blendedColour(lineColour(static_cast<int>(set), top), faded_);
        styles.push_back(style);
    }
    lines_->setStyles(std::move(styles));
    lines_->setPaper(background_);
    top_->setPaper(background_);
    const double line_px = y_max_ > y_min_ ? line_width(baselines_, order, y_max_ - y_min_, height()) : 1.0;
    for (ScanLines* item : {lines_, top_}) {
        item->setYMin(y_min_);
        item->setYMax(y_max_);
        // Highlighting, the other lines are thinner than the shown one's (the owner, 2026-10-27).
        item->setLineWidth(item == lines_ && top >= 0 ? recededWidth(line_px) : line_px);
    }
    top_->setVisible(top >= 0);
    if (top >= 0) {
        if (top != top_dataset_ || top_fed_builds_ != reduction_changes_) {
            const Reduction& reduction = reductions_[static_cast<std::size_t>(top)];
            top_->setTraces({{reduction.x, reduction.v}});
            top_dataset_ = top;
            top_fed_builds_ = reduction_changes_;
        }
        ScanLines::Style style = style_of(static_cast<std::size_t>(top));
        style.colour.setAlphaF(1.0F);
        top_->setStyles({style});
    }
    // Stacked shows the excluded ranges on the curves themselves, so no band is drawn over them.
    lines_->setBands({}, excluded_tint(dark_));
}

QSGNode* ScanLayer::updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) {
    // Not painted while not shown, whatever asked for it (a resize, an update already queued); the GUI thread waits
    // while the scene is synchronised, so the flags are read and written safely here.
    if (deferred()) {
        return old;
    }
    QSGNode* node = QQuickPaintedItem::updatePaintNode(old, data);
    if (!lines_on_gpu()) {
#if EDI_UI_INSTRUMENTATION
        // The base call painted the reductions into the scene graph texture.
        if (ui_trace_tab_payloads()) trace_consumed_payload_ = node ? traceReductionPayload() : QJsonObject();
#endif
        ++redraws_;
        QMetaObject::invokeMethod(this, &ScanLayer::redrawCountChanged, Qt::QueuedConnection);
    }
    return node;
}

void ScanLayer::paint(QPainter* painter) {
    if (deferred()) {
        return;
    }
    if (!model_ || lines_on_gpu() || !(x_max_ > x_min_) || !(y_max_ > y_min_) || width() <= 0.0 || height() <= 0.0) {
        return;
    }
    noteUpload();
    const std::vector<edi::ScanRowSpan>& spans = model_->spans();
    const double span = display_max_ - display_min_;
    const auto py = [this](double y) { return (y_max_ - y) / (y_max_ - y_min_) * height(); };
    const int pixel_columns = std::max(1, static_cast<int>(std::ceil(width())));
    const int pixel_rows = std::max(1, static_cast<int>(std::ceil(height())));
    const auto excluded = [&](const QColor& colour) {
        for (const QRect& band : excluded_bands(*model_, spans, x_min_, x_max_, y_min_, y_max_, pixel_columns, pixel_rows,
                                                 mode_ == QLatin1String("map") ? &map_demand_ : nullptr)) {
            painter->fillRect(band, colour);
        }
    };

    if (mode_ == QLatin1String("map")) {
        const std::vector<float> none(static_cast<std::size_t>(pixel_columns), std::numeric_limits<float>::quiet_NaN());
        const auto values = [&](std::size_t set) -> const std::vector<float>& {
            return reductions_[set].v.size() == none.size() ? reductions_[set].v : none;
        };
        std::vector<edi::ScanMapColour> table =
            edi::scan_colour_table(colour_map_.toStdString(), background_.name().toStdString(), dark_);
        if (reversed_) {
            std::reverse(table.begin(), table.end());
        }
        // One image pixel per plot pixel, so no row of the plot is drawn twice and nothing shows between datasets. Up,
        // each dataset is one band out to halfway to its neighbours, blended into the next only near their edge when
        // smooth (below); beyond the first or the last row, out to its extent, it is that dataset's. A column left
        // empty stays clear.
        QImage image(pixel_columns, pixel_rows, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        for (int j = 0; j < pixel_rows && static_cast<std::size_t>(j) < map_pixels_.size(); ++j) {
            const auto& pixel = map_pixels_[static_cast<std::size_t>(j)];
            if (pixel.band == MapPixelRow::none) continue;
            const auto& own = values(pixel.band);
            const auto& a = values(pixel.lower);
            const auto& b = values(pixel.upper);
            // Every row keeps its full colour: blended toward the background, a map's low intensities read as empty,
            // and the highlighted run is marked by its label (the owner, 2026-11-17).
            const bool faded = false;
            const double keep = faded ? faded_ : 1.0;
            QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(j));
            for (int i = 0; i < pixel_columns; ++i) {
                const auto at = static_cast<std::size_t>(i);
                const double va = static_cast<double>(a[at]), vb = static_cast<double>(b[at]);
                // A band is its own dataset's, out to halfway to each neighbouring row, empty where that dataset has no
                // point. Stepped, its edges are hard; smooth, it blends into its neighbour's only in the edge zone, and
                // never into or out of an empty column, so no band shows a neighbour's data. One rule for scan values,
                // files and datablocks (the owner, 2026-10-22): blending from row to row had invented patterns between
                // a sparse scan's rows.
                const double value = !smooth_rows_ || pixel.lower == pixel.upper || !std::isfinite(va) || !std::isfinite(vb)
                                         ? static_cast<double>(own[at])
                                         : va + (vb - va) * pixel.share;
                const edi::ScanMapColour colour = edi::scan_table_colour(table, (value - display_min_) / span);
                const auto mix = [keep](int channel, int base) { return static_cast<int>(std::lround(base + (channel - base) * keep)); };
                line[i] = keep < 1.0 && colour.a > 0 ? qRgba(mix(colour.r, background_.red()), mix(colour.g, background_.green()),
                                                             mix(colour.b, background_.blue()), colour.a)
                                                       : qRgba(colour.r, colour.g, colour.b, colour.a);
            }
        }
        painter->drawImage(QRectF(0, 0, static_cast<double>(pixel_columns), static_cast<double>(pixel_rows)), image);
        // Over the colours, the excluded ranges wash them towards the plot's background, as a band greys a pattern;
        // with only the included range they hold no colours, and take the pattern chart's tint as empty gaps.
        // Hidden, they are empty cells with no tint (the owner, 2026-10-27).
        if (!included_only_) {
            QColor wash = background_;
            wash.setAlphaF(0.6F);
            excluded(wash);
        }
        return;
    }

    // Stacked, painted: each dataset's reduced trace, from the top row down, its excluded stretches dimmed under it.
    const auto& order = drawn_datasets_;
    const qreal width_px = line_width(baselines_, order, y_max_ - y_min_, height());
    // Highlighted, the shown dataset is drawn last, over the others, which are faded.
    const int top = highlighted();
    std::vector<std::size_t> drawn = order;
    if (top >= 0) {
        std::erase(drawn, static_cast<std::size_t>(top));
        if (std::isfinite(baselines_[static_cast<std::size_t>(top)])) {
            drawn.push_back(static_cast<std::size_t>(top));
        }
    }
    // Each dataset's line, its colour and its extent down the plot, in item pixels.
    struct Line {
        QPainterPath path;
        QColor colour;
        double width = 0.0;
        double top = 0.0, bottom = 0.0;
    };
    std::vector<Line> lines;
    lines.reserve(drawn.size() * 2);
    // The excluded stretches first, dimmed, under every line; then the lines.
    for (const bool stretches : {true, false}) {
        for (const std::size_t set : drawn) {
            const Reduction& reduction = reductions_[set];
            const std::vector<float>& xs = stretches ? reduction.excluded_x : reduction.x;
            const std::vector<float>& vs = stretches ? reduction.excluded_v : reduction.v;
            Line line;
            bool drawing = false;
            for (std::size_t k = 0; k < xs.size(); ++k) {
                const double x = static_cast<double>(xs[k]);
                const double y = py(stackedY(set, static_cast<double>(vs[k])));
                if (!std::isfinite(x) || !std::isfinite(y)) {
                    drawing = false;
                } else if (drawing) {
                    line.path.lineTo(x, y);
                } else {
                    line.path.moveTo(x, y);
                    drawing = true;
                }
            }
            if (line.path.isEmpty()) {
                continue;
            }
            const QRectF bounds = line.path.boundingRect();
            line.top = bounds.top() - width_px;
            line.bottom = bounds.bottom() + width_px;
            const QColor colour = lineColour(static_cast<int>(set), top);
            line.colour = stretches ? blendedColour(colour, faded_) : colour;
            line.width = top >= 0 && static_cast<int>(set) != top ? recededWidth(width_px) : width_px;
            lines.push_back(std::move(line));
        }
    }
    // Stroked in horizontal tiles, one per thread: every core, one while a fit runs or in a browser; EDI_SCAN_PAINT_THREADS sets the
    // count to compare the drawings (never set in use). Each thread strokes, in order, the lines that cross its tile into
    // an image of the whole plot clipped to the tile; Qt's strokers place a line by the image, not by the clip, so each
    // pixel is drawn exactly as one image of the whole plot would draw it, whatever the number of tiles. The width in
    // item pixels, as the pattern chart's lines, whatever the device pixel ratio: a cosmetic pen (Qt's fast stroker) as
    // wide in device pixels as the line is in item pixels times the ratio. Joins round, so a peak keeps its tip; ends
    // stop at their points, as a square cap would reach half the width past a break and fill a one-pixel gap.
    // The ratio is the painter's whole scale: Qt paints this item into a texture of device pixels through a scaled
    // transform on a device that reports a ratio of 1, so the device's ratio alone would stroke at item resolution and
    // the texture would stretch the lines.
    // Its size, not its sign: a mirrored transform (macOS's Metal texture) gives a negative m11, and a negative pen width
    // warns on every frame.
    const QTransform transform = painter->deviceTransform();
    const qreal scale = std::hypot(transform.m11(), transform.m12());
    const qreal ratio = std::isfinite(scale) && scale > 0.0 ? scale
                        : window() != nullptr                ? window()->effectiveDevicePixelRatio()
                                                             : 1.0;
    const int device_width = std::max(1, static_cast<int>(std::ceil(width() * ratio)));
    const int device_height = std::max(1, static_cast<int>(std::ceil(height() * ratio)));
#ifdef __EMSCRIPTEN__
    // One tile, drawn here: a browser starts a further thread only when this one is free, so waiting here for threads that
    // are not running yet would never end.
    const int threads = 1;
#else
    const int forced = qEnvironmentVariableIntValue("EDI_SCAN_PAINT_THREADS");
    const int threads = forced > 0 ? forced : busy_ ? 1 : QThreadPool::globalInstance()->maxThreadCount();
#endif
    const int tiles = std::clamp(threads, 1, std::max(1, device_height / 16));
    const bool smooth = painter->testRenderHint(QPainter::Antialiasing);
    std::vector<QImage> images(static_cast<std::size_t>(tiles));
    std::vector<int> firsts(static_cast<std::size_t>(tiles) + 1);
    for (int t = 0; t <= tiles; ++t) {
        firsts[static_cast<std::size_t>(t)] = static_cast<int>(static_cast<long long>(device_height) * t / tiles);
    }
    const auto stroke = [&](int t) {
        const int first = firsts[static_cast<std::size_t>(t)], last = firsts[static_cast<std::size_t>(t) + 1];
        QImage& image = images[static_cast<std::size_t>(t)];
        image = QImage(device_width, device_height, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(ratio);
        QPainter tile(&image);
        tile.setCompositionMode(QPainter::CompositionMode_Source);
        tile.fillRect(QRectF(0.0, first / ratio, device_width / ratio, (last - first) / ratio), Qt::transparent);
        tile.setCompositionMode(QPainter::CompositionMode_SourceOver);
        tile.setRenderHint(QPainter::Antialiasing, smooth);
        tile.setClipRect(QRectF(0.0, first / ratio, device_width / ratio, (last - first) / ratio));
        const double from = first / ratio, to = last / ratio;
        for (const Line& line : lines) {
            if (line.bottom < from || line.top > to) {
                continue;
            }
            QPen pen(line.colour);
            pen.setWidthF(line.width * ratio);
            pen.setCosmetic(true);
            pen.setCapStyle(Qt::FlatCap);
            pen.setJoinStyle(Qt::RoundJoin);
            tile.setPen(pen);
            tile.setBrush(Qt::NoBrush);
            // A copy with points of its own: Qt converts a path when it is first drawn and keeps the result in the data all
            // plain copies share, without a lock, so another tile could lose the points it is reading.
            QPainterPath own;
            own.addPath(line.path);
            tile.drawPath(own);
        }
    };
    if (tiles == 1) {
        stroke(0);
    } else {
        std::vector<int> indices(static_cast<std::size_t>(tiles));
        std::iota(indices.begin(), indices.end(), 0);
        QThreadPool pool;
        pool.setMaxThreadCount(tiles);
        QtConcurrent::blockingMap(&pool, indices, stroke);
    }
    // Each tile copied pixel for pixel: no smoothing or antialiasing at a tile's edge, which may fall inside an item pixel.
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    for (int t = 0; t < tiles; ++t) {
        const int first = firsts[static_cast<std::size_t>(t)], last = firsts[static_cast<std::size_t>(t) + 1];
        painter->drawImage(QRectF(0.0, first / ratio, device_width / ratio, (last - first) / ratio),
                           images[static_cast<std::size_t>(t)], QRectF(0, first, device_width, last - first));
    }
    painter->restore();
}

ScanRowTicks::ScanRowTicks(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents, true); }

void ScanRowTicks::setScanLayer(ScanLayer* layer) {
    if (layer == layer_) {
        return;
    }
    if (layer_) {
        disconnect(layer_, nullptr, this, nullptr);
    }
    layer_ = layer;
    if (layer_) {
        for (const auto changed : {&ScanLayer::placementChanged, &ScanLayer::yMinChanged, &ScanLayer::yMaxChanged,
                                   &ScanLayer::coloursRevisionChanged, &ScanLayer::modelChanged, &ScanLayer::modeChanged, &ScanLayer::drawingRowsChanged}) {
            connect(layer_, changed, this, [this] { update(); });
        }
    }
    emit scanLayerChanged();
    update();
}

void ScanRowTicks::setTickWidth(double width) {
    if (width != tick_width_) {
        tick_width_ = width;
        emit tickWidthChanged();
        update();
    }
}

void ScanRowTicks::setPlotHeight(double height) {
    if (height != plot_height_) {
        plot_height_ = height;
        emit plotHeightChanged();
        update();
    }
}

QSGNode* ScanRowTicks::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    // A transform node: under a plain one, Qt's software painter draws replaced ticks at the window's corner.
    auto* root = old != nullptr ? old : new QSGTransformNode;
    while (QSGNode* child = root->firstChild()) {
        root->removeChildNode(child);
        delete child;
    }
    const ScanViewModel* model = layer_ ? layer_->model() : nullptr;
    const double low = layer_ ? layer_->property("yMin").toDouble() : 0.0;
    const double high = layer_ ? layer_->property("yMax").toDouble() : 0.0;
    if (model == nullptr || window() == nullptr || !(high > low) || plot_height_ < 1.0) {
        return root;
    }
    std::vector<int> ticks(static_cast<std::size_t>(std::ceil(plot_height_)), -1);
    const auto place = [&](int set) {
        const double at = layer_->rowOf(set);
        if (!std::isfinite(at) || at < low || at > high) return;
        const auto row = static_cast<std::size_t>(std::clamp(std::floor((high - at) / (high - low) * plot_height_), 0.0, plot_height_ - 1.0));
        ticks[row] = set;
    };
    if (layer_->property("mode").toString() == QLatin1String("stacked")) {
        for (const auto set : layer_->drawnDatasets()) place(static_cast<int>(set));
    } else {
        for (int set = 0; set < model->count(); ++set) place(set);
    }
    for (std::size_t row = 0; row < ticks.size(); ++row) {
        const int set = ticks[row];
        if (set < 0) continue;
        QSGRectangleNode* tick = window()->createRectangleNode();
        tick->setRect(QRectF(0.0, static_cast<double>(row), tick_width_, 1.0));
        tick->setColor(layer_->colourOf(set));
        root->appendChildNode(tick);
    }
    return root;
}

ScanColourBar::ScanColourBar(QQuickItem* parent) : QQuickPaintedItem(parent) {}

void ScanColourBar::setColourMap(const QString& map) {
    if (map != colour_map_) {
        colour_map_ = map;
        emit colourMapChanged();
        update();
    }
}

void ScanColourBar::setBackground(const QColor& colour) {
    if (colour != background_) {
        background_ = colour;
        emit backgroundChanged();
        update();
    }
}

void ScanColourBar::setDark(bool dark) {
    if (dark != dark_) {
        dark_ = dark;
        emit darkChanged();
        update();
    }
}

void ScanColourBar::setReversed(bool reversed) {
    if (reversed != reversed_) {
        reversed_ = reversed;
        emit reversedChanged();
        update();
    }
}

void ScanColourBar::paint(QPainter* painter) {
    const int rows = static_cast<int>(std::ceil(height()));
    if (rows <= 0 || width() <= 0.0) {
        return;
    }
    std::vector<edi::ScanMapColour> table =
        edi::scan_colour_table(colour_map_.toStdString(), background_.name().toStdString(), dark_);
    if (reversed_) {
        std::reverse(table.begin(), table.end());
    }
    QImage image(1, rows, QImage::Format_ARGB32);
    for (int j = 0; j < rows; ++j) {
        const double t = rows == 1 ? 1.0 : 1.0 - static_cast<double>(j) / static_cast<double>(rows - 1);
        const edi::ScanMapColour colour = edi::scan_table_colour(table, t);
        image.setPixel(0, j, qRgba(colour.r, colour.g, colour.b, colour.a));
    }
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter->drawImage(QRectF(0, 0, width(), static_cast<double>(rows)), image);
}

}  // namespace edi_app
