// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SERIES_VIEW_OBSERVER_HPP
#define EDI_APP_SERIES_VIEW_OBSERVER_HPP

#if EDI_UI_INSTRUMENTATION
#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QSet>
#include <optional>
#include <vector>

class QAbstractItemModel;
class QQuickItem;
class QQuickWindow;

namespace edi_app {

class ProjectViewModel;

// Passive GUI-thread observations of initialized series views and their actual models.
class SeriesViewObserver final : public QObject {
   public:
    explicit SeriesViewObserver(QQuickWindow& window, QObject* parent = nullptr);

    void observeLazyBaseline();
    void writeHierarchy(const QList<QPointer<QQuickItem>>& page_buttons, const QJsonObject& active_state);
    void observeScanResults(ProjectViewModel& project);
    void beginHiddenInterval();
    void finishHiddenInterval();
    void observeVisibleViews(qint64 last_swapped_frame);
    QList<QQuickItem*> pendingShownViews() const;

   private:
    struct View {
        QString id;
        QPointer<QAbstractItemModel> model;
        QList<QMetaObject::Connection> connections;        // the view's input sources
        QList<QMetaObject::Connection> model_connections;  // the model its rows are drawn from, replaced with it
        QPointer<QQuickItem> holder;  // the item whose `model` the rows are drawn from (observeTable)
    };
    struct CensusView {
        QString id;
        QString kind;
        QString type;
        QString page;
        QString tab;
        bool reachable = false;
        QPointer<QQuickItem> item;
        QString input_hash;
        qint64 input_generation = 0;
        qint64 newest_invalidated_input = 0;
        bool hidden = false;
        QJsonObject hidden_end;
        bool before_show = false;
        qint64 exposure_frame = -1;
        bool observed_shown = false;
        bool after_show = false;
        QString pending_state;  // the last unfinished catch-up state written to the app log
    };
    struct EvolutionObservation {
        qint64 last_upload = 0;
        qint64 uploads = 0;
        qint64 consumed_generation = 0;
        qint64 wanted_generation = 0;
        qint64 wanted_index_end = 0;
    };

    View& viewFor(QQuickItem& item);
    QJsonObject snapshotRow(const CensusView& view) const;
    void sampleInputs(bool before);
    bool recordSampledInput(CensusView& view, const QString& after, bool invalidated, qint64 generation = -1);
    void observeInputSources(CensusView& view);
    bool recordInputChange(const QQuickItem* item, bool invalidated, qint64 generation = -1);
    void recordReportInvalidation(qint64 index_end, qint64 project_revision);
    void writeSnapshot(const char* event) const;
    void countTableChange(const QQuickItem& item);
    void observeModel(QAbstractItemModel& model, QQuickItem& item);
    void observeTable(QQuickItem& item, const QString& type);
    void syncTableModel(QQuickItem& item);
    void applyRowDigest(int row, std::optional<quint64> digest);
    void recordEvolutionInvalidation(qint64 index_end);

    QQuickWindow& window_;
    QHash<QQuickItem*, View> views_;
    // Each observed table's model notifications while it displayed that model: the work a table does.
    QHash<const QQuickItem*, qint64> table_changes_;
    QSet<const QQuickItem*> filling_tables_;  // shown report tables changed since their last counted refresh
    QList<CensusView> census_;
    QSet<QString> named_views_;
    QSet<QString> mounted_before_expand_;
    QString active_page_at_census_;
    QString active_tab_at_census_;
    bool observed_before_expand_ = false;
    enum class Phase { Setup, Hidden, Showing };
    Phase phase_ = Phase::Setup;
    quint64 next_view_ = 0;
    std::vector<std::optional<quint64>> row_digests_;
    QByteArray index_digest_;
    qint64 results_generation_ = 0;
    qint64 last_changed_index_end_ = 0;
    QPointer<ProjectViewModel> project_;
    QMetaObject::Connection results_connection_;
    QMetaObject::Connection evolution_connection_;
    QMetaObject::Connection report_connection_;
    EvolutionObservation evolution_;
    qint64 report_swaps_ = 0;
    qint64 observed_report_generation_ = 0;
    qint64 observed_report_frame_ = -1;
    qint64 report_wanted_index_end_ = -1;
    qint64 report_wanted_project_revision_ = -1;
};

}  // namespace edi_app
#endif

#endif  // EDI_APP_SERIES_VIEW_OBSERVER_HPP
