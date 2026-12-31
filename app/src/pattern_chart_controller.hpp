// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_PATTERN_CHART_CONTROLLER_HPP
#define EDI_APP_PATTERN_CHART_CONTROLLER_HPP

#include <QColor>
#include <QFont>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QtGraphs/QXYSeries>
#include <QtQml/qqmlregistration.h>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "range_animation.hpp"
#include "chart_models.hpp"
#include "edi/presentation.hpp"
#include "experiment_view_model.hpp"
#include "measured_layer.hpp"
#include "report_view_model.hpp"

namespace edi_app {

// How an axis writes its tick labels, by the rule for numbers (ADR-0017 §21): all its ticks in decimals, or all with a
// power of ten when that makes the longest label shorter, trailing zeros dropped. `decimals` and `digits` are the fewest that write every tick exactly, or else tell them apart;
// `quantum` is the size below which a tick is zero (the rounding left in a computed tick).
struct AxisLabels {
    int decimals = 0;
    int digits = 3;
    double quantum = 0.0;
    bool scientific = false;
};
AxisLabels axis_labels(const std::vector<double>& ticks);
QString axis_label(double value, const AxisLabels& format);
// The same format as text, for QML to keep and hand back, and read back.
QString axis_labels_text(const AxisLabels& format);
AxisLabels axis_labels_from_text(const QString& text);
// The ticks of an axis: every whole multiple of `step` inside [low, high].
std::vector<double> axis_ticks(double low, double high, double step);
// The round step (1, 2, 2.5 or 5 times a power of ten) for an axis `pixels` long whose labels, written by axis_label in
// `font`, leave at least a gap between neighbours (their widths along a horizontal axis, their height along a vertical
// one); of the steps that leave it, the one whose tick count is nearest `target`. Without a size it is the step nearest
// `target` ticks.
double labelled_step(double low, double high, double pixels, const QFont& font, bool horizontal, int target);

// One Bragg row's label (edi::BraggRowLabel): the structure's name, its colour, the row's centre in rows from the
// bottom, and whether its ticks are hidden. QML reads a list of them as an array.
struct BraggLabel {
    Q_GADGET
    QML_VALUE_TYPE(braggLabel)
    Q_PROPERTY(QString text MEMBER text CONSTANT)
    Q_PROPERTY(QColor color MEMBER color CONSTANT)
    Q_PROPERTY(double centre MEMBER centre CONSTANT)
    Q_PROPERTY(bool hidden MEMBER hidden CONSTANT)
    Q_PROPERTY(bool magnetic MEMBER magnetic CONSTANT)
    Q_PROPERTY(QString icon MEMBER icon CONSTANT)

   public:
    QString text;
    QColor color;
    double centre = 0.0;
    bool hidden = false;  // its ticks are hidden from the legend
    bool magnetic = false;  // a magnetic structure's magnetic row
    QString icon;           // edi::structure_icon
    bool operator==(const BraggLabel&) const = default;
};

// One pattern chart (edi ADR-0017 §15, ADR-0021). It draws what the core's edi::present_pattern
// returns and computes nothing: it owns the view (the x range, the main y range, the plot width, the y
// scale, the theme), asks the core for the presentation of the experiment's captured pattern, and
// replaces the QML-declared series with typed point lists. From a publication to QXYSeries::replace
// every step is here in C++; no QVariant and no JavaScript per point or per series.
class PatternChartController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(edi_app::ExperimentViewModel* experiment READ experiment WRITE setExperiment NOTIFY experimentChanged)
    // The report's input (edi ADR-0036): with `report` set the chart draws the report model's presentation of
    // `reportExperiment` as it is, instead of presenting an experiment. It has no view to change, so the zoom, the
    // pan and the hover read-out do nothing.
    Q_PROPERTY(edi_app::ReportViewModel* report READ report WRITE setReport NOTIFY reportChanged)
    Q_PROPERTY(QString reportExperiment READ reportExperiment WRITE setReportExperiment NOTIFY reportExperimentChanged)
    // The chart is shown: a hidden chart is only marked dirty, and refreshed when it is shown again.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool dark READ dark WRITE setDark NOTIFY darkChanged)
    // The palette, a token of edi::colour_scheme_from_name (data/palettes): the experiments' and structures' colours,
    // each at its position (ExperimentViewModel::colourPositions).
    Q_PROPERTY(QString colourScheme READ colourScheme WRITE setColourScheme NOTIFY colourSchemeChanged)
    // The main plot area, in logical pixels, and the window's device pixel ratio: the decimation's width.
    Q_PROPERTY(qreal plotWidth READ plotWidth WRITE setPlotWidth NOTIFY plotWidthChanged)
    Q_PROPERTY(qreal plotHeight READ plotHeight WRITE setPlotHeight NOTIFY plotHeightChanged)
    // The residual plot area's height: the residual's y range gives one intensity unit the height it has in
    // the main pane (edi ADR-0017 §15).
    Q_PROPERTY(qreal residualPlotHeight READ residualPlotHeight WRITE setResidualPlotHeight NOTIFY
                   residualPlotHeightChanged)
    Q_PROPERTY(qreal devicePixelRatio READ devicePixelRatio WRITE setDevicePixelRatio NOTIFY devicePixelRatioChanged)
    // The axis labels' font: the tick steps leave room for the widest label written in it.
    Q_PROPERTY(QFont labelFont READ labelFont WRITE setLabelFont NOTIFY labelFontChanged)
    Q_PROPERTY(YScale yScale READ yScale WRITE setYScale NOTIFY yScaleChanged)
    // The x axis, by token: "native" (the experiment's own, 2θ or time-of-flight), "d_spacing", "q" or
    // "sin_theta_over_lambda". Off the native axis the pattern is the d-spacing capture, converted for Q and sinθ/λ
    // (edi::capture_pattern), which needs a calculated pattern; until then the chart stays on the experiment's axis.
    Q_PROPERTY(QString xAxis READ xAxis WRITE setXAxis NOTIFY xAxisChanged)
    // For a single crystal on Q or sinθ/λ, whether the intensities are F² (the default) or F
    // (ExperimentViewModel::singleCrystalPattern).
    Q_PROPERTY(bool squared READ squared WRITE setSquared NOTIFY squaredChanged)
    // The Bars style's bars as thin lines, one pixel wide at any zoom, instead of a fixed width on the axis.
    Q_PROPERTY(bool thinBars READ thinBars WRITE setThinBars NOTIFY thinBarsChanged)
    // A bar's width in pixels: each bar's fill is a line this wide (the band panes' bottom series).
    Q_PROPERTY(double barWidth READ barWidth NOTIFY barWidthChanged)
    // The structure curves are drawn as bars: a single crystal's nuclear and magnetic parts (the owner, 2026-11-16).
    Q_PROPERTY(bool componentBars READ componentBars NOTIFY componentBarsChanged)
    // Whether the x axis is d-spacing; setting it chooses d-spacing or the native axis.
    Q_PROPERTY(bool dSpacing READ dSpacing WRITE setDSpacing NOTIFY dSpacingChanged)
    // Whether the shown experiment has a current d column: until a calculation gives one, d cannot be chosen.
    Q_PROPERTY(bool dAvailable READ dAvailable NOTIFY dAvailableChanged)
    // Only the included range (edi ADR-0044): the x range runs from the first to the last included point, and the
    // excluded regions show no measured points or ticks. A change starts both ranges over.
    Q_PROPERTY(bool includedOnly READ includedOnly WRITE setIncludedOnly NOTIFY includedOnlyChanged)
    // Every curve with the background subtracted (edi::PatternView::subtract_background; off by default, an app setting
    // shared with the scan views), and whether the shown experiment declares a background to subtract
    // (edi::has_background), fitted or not.
    Q_PROPERTY(bool subtractBackground READ subtractBackground WRITE setSubtractBackground NOTIFY
                   subtractBackgroundChanged)
    Q_PROPERTY(bool backgroundAvailable READ backgroundAvailable NOTIFY backgroundAvailableChanged)
    // How long a box zoom, a wheel zoom and a reset move the axis ranges (easydiffractionbeta's
    // ChartView.SeriesAnimations, EaStyle.Times.chartAnimation), in milliseconds; 0: at once.
    Q_PROPERTY(int animationDuration READ animationDuration WRITE setAnimationDuration NOTIFY animationDurationChanged)
    // The QML-declared series this controller fills.
    Q_PROPERTY(QXYSeries* measuredSeries MEMBER measured_series_ NOTIFY measuredSeriesChanged)
    Q_PROPERTY(edi_app::MeasuredLayer* measuredLayer MEMBER measured_layer_ NOTIFY measuredLayerChanged)
    Q_PROPERTY(QXYSeries* calculatedSeries MEMBER calculated_series_ NOTIFY calculatedSeriesChanged)
    Q_PROPERTY(QXYSeries* backgroundSeries MEMBER background_series_ NOTIFY backgroundSeriesChanged)
    Q_PROPERTY(QXYSeries* residualSeries MEMBER residual_series_ NOTIFY residualSeriesChanged)
    // What the three panes show.
    Q_PROPERTY(double xMin READ xMin NOTIFY xMinChanged)
    Q_PROPERTY(double xMax READ xMax NOTIFY xMaxChanged)
    Q_PROPERTY(double yMin READ yMin NOTIFY yMinChanged)
    Q_PROPERTY(double yMax READ yMax NOTIFY yMaxChanged)
    Q_PROPERTY(double residualMin READ residualMin NOTIFY residualMinChanged)
    Q_PROPERTY(double residualMax READ residualMax NOTIFY residualMaxChanged)
    // The ticks (edi ADR-0017 §15): round values; five on the main y axis and three on the residual's (top, 0,
    // bottom) when the ranges are the fitted ones, about five along x.
    Q_PROPERTY(double xTickInterval READ xTickInterval NOTIFY xTickIntervalChanged)
    Q_PROPERTY(double xTickAnchor READ xTickAnchor NOTIFY xTickAnchorChanged)
    Q_PROPERTY(double yTickInterval READ yTickInterval NOTIFY yTickIntervalChanged)
    Q_PROPERTY(double yTickAnchor READ yTickAnchor NOTIFY yTickAnchorChanged)
    Q_PROPERTY(double residualTickInterval READ residualTickInterval NOTIFY residualTickIntervalChanged)
    Q_PROPERTY(int braggRows READ braggRows NOTIFY braggRowsChanged)
    Q_PROPERTY(double braggHeight READ braggHeight NOTIFY braggHeightChanged)
    Q_PROPERTY(bool hasResidual READ hasResidual NOTIFY hasResidualChanged)
    Q_PROPERTY(bool hasData READ hasData NOTIFY hasDataChanged)
    Q_PROPERTY(bool current READ current NOTIFY currentChanged)
    Q_PROPERTY(QString xTitle READ xTitle NOTIFY xTitleChanged)
    Q_PROPERTY(QString yTitle READ yTitle NOTIFY yTitleChanged)
    Q_PROPERTY(QString residualTitle READ residualTitle NOTIFY residualTitleChanged)
    // The Bragg rows' labels (edi::BraggRowLabel): maps of `text`, `color` and `centre`, the row's middle in the
    // Bragg pane's units (row k from the bottom spans k to k + 1).
    Q_PROPERTY(QList<edi_app::BraggLabel> braggLabels READ braggLabels NOTIFY braggLabelsChanged)
    // The legend's rows and the excluded bands, as typed models (chart_models.hpp): the controller replaces
    // their rows at each refresh.
    Q_PROPERTY(edi_app::ChartLegendModel* legend READ legend CONSTANT)
    Q_PROPERTY(edi_app::ChartBandModel* excludedBands READ excludedBands CONSTANT)
    // The style table's colours for the theme and the experiment (edi::pattern_style_table), set by each drawing from
    // the table it draws with, as the legend and the Bragg row labels are.
    Q_PROPERTY(QColor measuredColor READ measuredColor NOTIFY measuredColorChanged)
    Q_PROPERTY(QColor calculatedColor READ calculatedColor NOTIFY calculatedColorChanged)
    // The calculated bars' outline: their structure's colour as thin lines. The legend's entry has it too.
    Q_PROPERTY(QColor calculatedBarColor READ calculatedBarColor NOTIFY calculatedBarColorChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor NOTIFY backgroundColorChanged)
    Q_PROPERTY(QColor residualColor READ residualColor NOTIFY residualColorChanged)
    Q_PROPERTY(QColor excludedColor READ excludedColor NOTIFY excludedColorChanged)
    // Each structure's tick colour, by its place: one per `bragg.<place>` row of the style table.
    Q_PROPERTY(QList<QColor> braggColors READ braggColors NOTIFY braggColorsChanged)
    // Each structure's curve over the background (edi ADR-0017 §15): whether it is drawn, and, for each one drawn,
    // in presentation order, its outline colour and its fill colour, index for index.
    Q_PROPERTY(bool structureCurves READ structureCurves WRITE setStructureCurves NOTIFY structureCurvesChanged)
    Q_PROPERTY(QList<QColor> structureCurveColors READ structureCurveColors NOTIFY structureCurveColorsChanged)
    Q_PROPERTY(QList<QColor> structureCurveFills READ structureCurveFills NOTIFY structureCurveFillsChanged)
    // How the measured pattern is drawn (the owner, 2026-10-22): "band", measured ± s.u. as two lines with a fill
    // between them, the residual drawn the same way; "line"; "points", markers with error bars; "linePoints", all
    // three. Anything else is "band".
    Q_PROPERTY(QString measuredStyle READ measuredStyle WRITE setMeasuredStyle NOTIFY measuredStyleChanged)
    // Whether the chart presents a calculated pattern, which the structure curves need.
    Q_PROPERTY(bool hasCalculated READ hasCalculated NOTIFY hasCalculatedChanged)
    // The view the chart is showing or going to: [x min, x max, y min, y max], each a number or NaN for the data's own
    // range, and the title of the x axis they are on. Several charts that follow one view share it (edi ADR-0017
    // §15); setting it draws without an animation.
    Q_PROPERTY(QList<double> viewRanges READ viewRanges WRITE setViewRanges NOTIFY viewRangesChanged)
    Q_PROPERTY(QString viewRangesAxis READ viewRangesAxis WRITE setViewRangesAxis NOTIFY viewRangesAxisChanged)
    // How many times the series were replaced: what a test observes at a frame's synchronisation.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // The curves hidden by a click on their legend entry (the owner, 2026-10-25), by the entry's key: kept while the
    // app runs, cleared when another project's experiment is shown. A structure's entry hides its ticks and its
    // curve. `hiddenFitsRange`: hiding or showing fits the y range once to the curves still shown, and later fits
    // count only those; otherwise nothing moves and every fit counts the hidden curves too.
    Q_PROPERTY(QStringList hiddenSeries READ hiddenSeries NOTIFY hiddenSeriesChanged)
    Q_PROPERTY(bool hiddenFitsRange READ hiddenFitsRange WRITE setHiddenFitsRange NOTIFY hiddenFitsRangeChanged)

   public:
    enum YScale { Linear, Sqrt, Log10 };
    Q_ENUM(YScale)

    explicit PatternChartController(QObject* parent = nullptr);
    ~PatternChartController() override;

    ExperimentViewModel* experiment() const { return experiment_; }
    void setExperiment(ExperimentViewModel* experiment);
    ReportViewModel* report() const { return report_; }
    void setReport(ReportViewModel* report);
    QString reportExperiment() const { return report_experiment_; }
    void setReportExperiment(const QString& experiment);
    bool active() const { return active_; }
    void setActive(bool active);
    bool dark() const { return dark_; }
    void setDark(bool dark);
    QString colourScheme() const { return colour_scheme_; }
    void setColourScheme(const QString& scheme);
    qreal plotWidth() const { return plot_width_; }
    void setPlotWidth(qreal width);
    qreal plotHeight() const { return plot_height_; }
    void setPlotHeight(qreal height);
    qreal residualPlotHeight() const { return residual_plot_height_; }
    void setResidualPlotHeight(qreal height);
    qreal devicePixelRatio() const { return device_pixel_ratio_; }
    void setDevicePixelRatio(qreal ratio);
    QFont labelFont() const { return label_font_; }
    void setLabelFont(const QFont& font);
    YScale yScale() const { return y_scale_; }
    void setYScale(YScale scale);
    QString xAxis() const;
    void setXAxis(const QString& token);
    bool squared() const { return squared_; }
    void setSquared(bool on);
    bool thinBars() const { return thin_bars_; }
    void setThinBars(bool on);
    double barWidth() const { return bar_width_; }
    bool componentBars() const { return component_bars_; }
    bool dSpacing() const { return axis_ == edi::PatternAxis::DSpacing; }
    Q_INVOKABLE double dOnAxis(double d) const { return edi::d_on_axis(axis_, d); }
    bool dAvailable() const { return d_available_; }
    void setDSpacing(bool on);
    bool includedOnly() const { return included_only_; }
    void setIncludedOnly(bool on);
    bool subtractBackground() const { return subtract_background_; }
    void setSubtractBackground(bool on);
    bool backgroundAvailable() const { return background_available_; }
    int animationDuration() const { return animation_duration_; }
    void setAnimationDuration(int milliseconds);

    double xMin() const { return shown_x_min_; }
    double xMax() const { return shown_x_max_; }
    double yMin() const { return shown_y_min_; }
    double yMax() const { return shown_y_max_; }
    double residualMin() const { return residual_min_; }
    double residualMax() const { return residual_max_; }
    double xTickInterval() const { return x_tick_; }
    double xTickAnchor() const { return x_anchor_; }
    double yTickInterval() const { return y_tick_; }
    double yTickAnchor() const { return y_anchor_; }
    double residualTickInterval() const { return residual_tick_; }
    int braggRows() const { return bragg_rows_; }
    double braggHeight() const { return bragg_height_; }
    bool hasResidual() const { return has_residual_; }
    bool hasData() const { return has_data_; }
#if EDI_UI_INSTRUMENTATION
    // The UI trace's view of an upload (ui_probe.hpp): how many times the series were filled, the content identity of
    // the measured data they were filled from, and whether the series objects the scene draws still hold that fill.
    qint64 traceGeneration() const { return trace_generation_; }
    qint64 traceSourceGeneration() const { return trace_source_generation_; }
    QString traceIdentity() const { return trace_identity_; }
    // The identity of the points this upload put into the series objects, read back from them right after the fill,
    // and the same identity read from the series objects now: equal while the scene holds that upload. Empty when no
    // series holds a finite point (no fill).
    QString traceUploadIdentity() const { return trace_upload_identity_; }
    QString traceBufferIdentity() const;
    const QString& traceViewId() const { return trace_view_id_; }
    QJsonObject traceConsumedWork() const;
    QJsonObject traceTabUpload() const { return trace_tab_upload_; }
    QJsonObject traceTabBuffer() const;
    const ExperimentViewModel* traceTabExperiment() const { return trace_tab_experiment_; }
    // The measured data as the scene draws them, read from the scene objects, for a check against the selected data
    // that does not go through this controller: the line's and the markers' points, and the band's edges at each x
    // (x, lower, upper).
    QList<QPointF> traceMeasuredLine() const;
    QList<QPointF> traceMeasuredMarks() const;
    QList<std::array<double, 3>> traceMeasuredBand() const;
    QList<std::array<double, 3>> traceBand(int pane) const;
    // Whether every series the chart draws holds what the given presentation draws (refresh's own fills, compared).
    bool traceMatches(const edi::PatternPresentation& expected) const;
    // What the chart presents its data with, so the trace can present the selected data itself and compare.
    edi::PatternView traceView() const { return view(); }
    edi::PatternAxis traceAxis() const { return axis_; }
    int traceExperimentPlace() const;
#endif
    bool current() const { return current_; }
    QString xTitle() const { return x_title_; }
    QString yTitle() const { return y_title_; }
    QString residualTitle() const { return residual_title_; }
    QList<BraggLabel> braggLabels() const { return bragg_labels_; }
    ChartLegendModel* legend() const { return legend_; }
    ChartBandModel* excludedBands() const { return excluded_bands_; }
    QColor measuredColor() const { return measured_color_; }
    QColor calculatedColor() const { return calculated_color_; }
    QColor calculatedBarColor() const { return calculated_bar_color_; }
    QColor backgroundColor() const { return background_color_; }
    QColor residualColor() const { return residual_color_; }
    QColor excludedColor() const { return excluded_color_; }
    QList<QColor> braggColors() const { return bragg_colors_; }
    bool structureCurves() const { return structure_curves_; }
    void setStructureCurves(bool on);
    QList<QColor> structureCurveColors() const { return structure_curve_colors_; }
    QList<QColor> structureCurveFills() const { return structure_curve_fills_; }
    bool hasCalculated() const { return has_calculated_; }
    QList<double> viewRanges() const;
    void setViewRanges(const QList<double>& ranges);
    QString viewRangesAxis() const;
    void setViewRangesAxis(const QString& axis);
    // The area (filled between its upper and lower series) and the outline of the structure curve at `index`, in
    // presentation order: the chart makes them as `structureCurveColors` grows and hands each over here.
    Q_INVOKABLE void setStructureSeries(int index, QXYSeries* upper, QXYSeries* lower, QXYSeries* outline);
    // A band's area (between its upper and lower series) and its two edges: pane 0 the measured band, 1 the
    // residual's.
    Q_INVOKABLE void setBandSeries(int pane, QXYSeries* upper, QXYSeries* lower, QXYSeries* top, QXYSeries* bottom);
    QString measuredStyle() const { return measured_drawing_; }
    void setMeasuredStyle(const QString& style);
    // The structures' tick series, one per `bragg.<place>` row of the style table, in place order: the chart makes
    // them as `braggColors` grows and hands each over here.
    Q_INVOKABLE void setBraggSeries(int place, QXYSeries* series);
    int revision() const { return revision_; }
    QStringList hiddenSeries() const { return hidden_; }
    bool hiddenFitsRange() const { return hidden_fits_range_; }
    void setHiddenFitsRange(bool on);
    // Hides the curve of a legend entry's key, or shows it again.
    Q_INVOKABLE void toggleSeries(const QString& key);
    // Every legend entry hidden but the measured data's, as clicks on each would hide them: with the residual and
    // every Bragg row hidden, their panes go too (the documentation's reduced-pattern figure).
    Q_INVOKABLE void hideAllButMeasured();

    // A style key's colour in the current theme, with the table's opacity.
    Q_INVOKABLE QColor color(const QString& styleKey) const;
    Q_INVOKABLE void cycleYScale();
    // The pointer, in logical pixels inside the main plot area (edi ADR-0017 §15).
    Q_INVOKABLE void zoomTo(double x0, double x1, double y0, double y1);  // a dragged box
    Q_INVOKABLE void wheelAt(double x, int angleDelta);                   // one notch is 120
    Q_INVOKABLE void panBy(double dx);                                    // a drag to the right is positive
    Q_INVOKABLE void reset();
    // The nearest presented point's text; `pane` is 0 main, 1 Bragg, 2 residual, and `height` that pane's.
    Q_INVOKABLE QString hoverAt(double x, double y, int pane, double height) const;
    // The read-out of the point under the pointer as diffraction-lib's plotly chart shows it
    // (edi::hover_readout): rich text, a line per value, each in its series' colour. Only a presented point
    // within plotly's default hover distance of the pointer (kHoverDistance pixels; a Bragg tick by its x
    // alone) is read; otherwise empty.
    Q_INVOKABLE QString hoverReadout(double x, double y, int pane, double height) const;
    // Where that point is in the pane, in the pointer's coordinates, for the label to sit by; (-1, -1)
    // when none is near. A Bragg tick's is at the pointer's height.
    Q_INVOKABLE QPointF hoverPoint(double x, double y, int pane, double height) const;
    // An axis label: the original value of a display value Qt Graphs printed on `scale`. The scale is an
    // argument so that a label bound to `yScale` is printed again when the scale changes.
    Q_INVOKABLE QString axisLabel(const QString& text, YScale scale) const;
    // The original value of a display value on `scale`, for a y label NumberText writes.
    Q_INVOKABLE double originalValue(double display, YScale scale) const;
    Q_INVOKABLE void refresh();

   signals:
    void experimentChanged();
    void reportChanged();
    void reportExperimentChanged();
    void activeChanged();
    void darkChanged();
    void colourSchemeChanged();
    void plotWidthChanged();
    void plotHeightChanged();
    void residualPlotHeightChanged();
    void devicePixelRatioChanged();
    void labelFontChanged();
    void yScaleChanged();
    void dSpacingChanged();
    void xAxisChanged();
    void squaredChanged();
    void thinBarsChanged();
    void barWidthChanged();
    void componentBarsChanged();
    void dAvailableChanged();
    void includedOnlyChanged();
    void subtractBackgroundChanged();
    void backgroundAvailableChanged();
    void animationDurationChanged();
    void measuredSeriesChanged();
    void measuredLayerChanged();
    void calculatedSeriesChanged();
    void backgroundSeriesChanged();
    void residualSeriesChanged();
    void xMinChanged();
    void xMaxChanged();
    void yMinChanged();
    void yMaxChanged();
    void residualMinChanged();
    void residualMaxChanged();
    void xTickIntervalChanged();
    void xTickAnchorChanged();
    void yTickIntervalChanged();
    void yTickAnchorChanged();
    void residualTickIntervalChanged();
    void braggRowsChanged();
    void braggHeightChanged();
    void hasResidualChanged();
    void hasDataChanged();
    void currentChanged();
    void xTitleChanged();
    void yTitleChanged();
    void braggLabelsChanged();
    void residualTitleChanged();
    void revisionChanged();
    void hiddenSeriesChanged();
    void hiddenFitsRangeChanged();
    void measuredColorChanged();
    void calculatedColorChanged();
    void calculatedBarColorChanged();
    void backgroundColorChanged();
    void residualColorChanged();
    void excludedColorChanged();
    void braggColorsChanged();
    void structureCurvesChanged();
    void measuredStyleChanged();
    void structureCurveColorsChanged();
    void structureCurveFillsChanged();
    void hasCalculatedChanged();
    void viewRangesChanged();
    void viewRangesAxisChanged();

   private:
    void invalidate();
    void invalidateLater();
    // One property's value and its own signal: only what changed notifies (the app's per-property rule).
    template <typename T>
    void publish(T& member, const T& value, void (PatternChartController::*changed)()) {
        if (!(member == value)) {
            member = value;
            emit(this->*changed)();
        }
    }
    bool scaleResidual();  // whether the residual's axis moved
    void presentShown();   // what the chart shows now (shown_), a hidden series without its points
    double axisStep(double low, double high, bool horizontal) const;
    QString styledTitle(const edi::AxisDescription& axis, const std::vector<edi::SeriesStyle>& table) const;
    // Whether the panes stay for a calculation still to come.
    bool publishPanes(const std::vector<edi::SeriesStyle>& table, const edi::PatternSeries* measured,
                      const edi::PatternSeries* calculated, const edi::PatternSeries* residual, int rows, int shown_rows);
    QList<BraggLabel> braggLabelsOf(const std::vector<edi::SeriesStyle>& table) const;
    edi::PatternView view() const;
    // The view moves to these ranges (unset: fitted) over `animationDuration`. Each frame is an ordinary
    // refresh at that frame's ranges — the pattern presented and decimated for them — so no point of a frame's
    // range is missing, and a frame costs what any refresh costs. A hidden chart, or a duration of 0, moves at
    // once.
    void animateTo(std::optional<double> x_min, std::optional<double> x_max, std::optional<double> y_min,
                   std::optional<double> y_max);
    // A running animation ends at once at its target: what changes the view another way starts from there.
    void finishAnimation();
    // The same without drawing, for a caller that draws next.
    void stopAnimation();
    void animationFrame();
    // The presented point nearest the pointer in `pane` and no farther than `within` pixels, or none.
    struct Nearest {
        const edi::PatternSeries* series = nullptr;
        std::size_t point = 0;
        QPointF at;
    };
    std::optional<Nearest> nearest(double x, double y, int pane, double height, double within) const;
    // Plotly's default `hoverdistance`, which diffraction-lib's charts keep.
    static constexpr double kHoverDistance = 20.0;
    double xOf(double pixel) const;

    QPointer<ExperimentViewModel> experiment_;
    QPointer<ReportViewModel> report_;
    QString report_experiment_;
    bool active_ = true, dark_ = false, dirty_ = true;
    // The first drawing's layout passes (refresh): whether the series were ever drawn, the plot size the last pass
    // laid the chart out at, the passes taken, and the changes counted (invalidate) then and now.
    bool drawn_once_ = false;
    QSizeF laid_out_size_{-1.0, -1.0};
    int layout_passes_ = 0;
    std::uint64_t changes_ = 0;
    std::uint64_t laid_out_changes_ = 0;
    static constexpr int kFirstLayoutPasses = 4;
    bool fills_cleared_ = false;  // a drag holds the filled areas empty until the release
    QString colour_scheme_ = QStringLiteral("main");
    // The style table the chart draws with: the report model's own in a report figure, else the palette's for the
    // project's experiments in the colour scheme.
    struct ScanStyles {
        edi::ColourScheme scheme{};
        std::size_t files{}, structures{};
        std::vector<std::size_t> structure_positions;
        std::vector<edi::SeriesStyle> table;
    };
    mutable std::optional<ScanStyles> scan_styles_;
    std::vector<edi::SeriesStyle> styles() const;
    // The colour scheme the chart is drawn in.
    edi::ColourScheme scheme() const;
    qreal plot_width_ = 0.0, plot_height_ = 0.0, residual_plot_height_ = 0.0, device_pixel_ratio_ = 1.0;
    QFont label_font_;
    bool label_font_set_ = false;
    YScale y_scale_ = Linear;
    edi::PatternAxis axis_ = edi::PatternAxis::Native;
    bool d_available_ = false;
    bool included_only_ = false;
    bool subtract_background_ = false;
    bool background_available_ = false;
    edi::PatternAxis axis() const { return axis_; }
    bool squared_ = true;
    bool thin_bars_ = false;
    double bar_width_ = 1.0;
    bool component_bars_ = false;
    // What the chart draws: a single crystal's reflections on Q or sinθ/λ, else the experiment's pattern on the axis.
    const edi::PatternSource& shownSource() const;
    // The view: unset means the data's full x range, and y ranges fitted to what is presented.
    std::optional<double> x_min_, x_max_, y_min_, y_max_;
    // The animation (the one every zooming chart moves with) and the view it ends in.
    RangeAnimation animation_;
    int animation_duration_ = 250;
    bool animating_ = false;
    std::optional<double> target_[4];
    QPointer<QXYSeries> measured_series_, calculated_series_, background_series_, residual_series_;
    QList<QPointer<QXYSeries>> bragg_series_;
    struct StructureSeries {
        QPointer<QXYSeries> upper, lower, outline;
    };
    QList<StructureSeries> structure_series_;
    struct BandSeries {
        QPointer<QXYSeries> upper, lower, top, bottom;
    };
    std::array<BandSeries, 3> band_series_;  // the measured band, the residual band, the calculated bars
    // What one drawing of a presentation puts in each series (fillsOf).
    struct Fills {
        QList<QPair<QPointer<QXYSeries>, QList<QPointF>>> series;
        void put(const QPointer<QXYSeries>& target, const QList<QPointF>& points) { series.append({target, points}); }
        bool marks_set = false;
        QList<QPointF> marks;
        QList<double> marks_low, marks_high;
        bool component_bars = false;
        bool missing = false;  // a structure curve whose series the chart has not handed over yet
        double bar_width = std::numeric_limits<double>::quiet_NaN();
    };
    static void addMarks(Fills& out, const edi::PatternSeries& measured);
    void fillBand(Fills& out, const edi::PatternSeries* series, std::size_t pane, double floor, double lift, bool held,
                  bool clear_fills) const;
    void fillBars(Fills& out, const edi::PatternSeries* series, std::size_t pane, double low_edge, double high_edge,
                  bool parts, bool held, bool clear_fills) const;
    void fillStructure(Fills& out, const edi::PatternSeries& series, const StructureSeries& target, bool held,
                       bool clear_fills) const;
    Fills fillsOf(const edi::PatternPresentation& shown, bool held, bool clear_fills) const;
    // Qt Graphs lays a view out inside the call that changes its height, with the points its areas hold at that moment.
    // So an area's points are for the axes in force, or there are none: an axis that is about to move empties its areas
    // first (ADR-0044).
    void emptyMainAreas(bool measured);  // the measured band's too, or only those a drag empties
    void emptyResidualArea();
    // The residual's area again after its axis moved between two drawings.
    void fillResidualArea();
    bool drawing_ = false;  // refresh() is at work, and fills every area at its end
    QString measured_drawing_ = QStringLiteral("band");  // how the measured data are drawn (measuredStyle)
    bool structure_curves_ = false, has_calculated_ = false;
    QList<QColor> structure_curve_colors_, structure_curve_fills_;
    std::string presented_x_;  // the x axis last presented, its quantity and unit
    std::string ranges_axis_;  // the x axis the ranges were given on, empty when they were not given
    QPointer<MeasuredLayer> measured_layer_;
    edi::PatternPresentation shown_;
    double shown_x_min_ = 0.0, shown_x_max_ = 1.0, shown_y_min_ = 0.0, shown_y_max_ = 1.0;
    // The fitted main y range last shown, and what it was fitted for: while a parameter is adjusted and nothing else
    // changed, the range holds and only grows (the owner, 2026-10-25).
    struct HeldRange {
        const void* experiment = nullptr;
        edi::PatternSource::Column measured;  // compared by its values: a preview publishes the same data anew
        std::string axis;
        int scale = -1;
        double x_min = 0.0, x_max = 0.0;
        double low = 0.0, high = 0.0;
    };
    std::optional<HeldRange> held_range_;
    // The x range and the main pane's y range with its ticks, as one drawing shows them.
    struct ShownRanges {
        double x_low, x_high, y_low, y_high, y_step, y_anchor;
    };
    ShownRanges mainRanges(const edi::PatternSeries* measured, const edi::PatternSeries* calculated);
    void holdRange(bool fitted, double x_low, double x_high, double& y_low, double& y_high, double& y_step, double& y_anchor);
    QStringList hidden_;
    bool hidden_fits_range_ = false;
    QPointer<QObject> hidden_project_;  // the project the hidden curves belong to
    // Whether a presented series (by id) is hidden: its own entry's, or its structure's.
    bool hiddenId(const std::string& id) const;
    double residual_min_ = -1.0, residual_max_ = 1.0, bragg_height_ = 0.0;
    double x_tick_ = 0.0, x_anchor_ = 0.0, y_tick_ = 0.0, y_anchor_ = 0.0, residual_tick_ = 0.0;
    int bragg_rows_ = 0, revision_ = 0;
    bool has_residual_ = false, has_data_ = false, current_ = false;
    // Whether the panes shown may stay while a dataset's calculation is to come: false until the first refresh of an
    // experiment (ADR-0102 rule 5).
    bool keeps_panes_ = false;
#if EDI_UI_INSTRUMENTATION
    qint64 trace_generation_ = 0;
    qint64 trace_source_generation_ = 0;
    QString trace_identity_;
    QString trace_view_id_;
    QList<QPointer<QXYSeries>> trace_series_;  // the series this upload filled, in a fixed order
    QString trace_upload_identity_;
    QJsonObject trace_tab_upload_;
    QPointer<ExperimentViewModel> trace_tab_experiment_;
#endif
    QString x_title_, y_title_, residual_title_;
    QColor measured_color_, calculated_color_, calculated_bar_color_, background_color_, residual_color_, excluded_color_;
    QList<QColor> bragg_colors_;
    QList<BraggLabel> bragg_labels_;
    ChartLegendModel* legend_;
    ChartBandModel* excluded_bands_;
};

}  // namespace edi_app

#endif  // EDI_APP_PATTERN_CHART_CONTROLLER_HPP
