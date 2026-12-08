// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SERIES_VIEW_OBSERVER_HPP
#define EDI_APP_SERIES_VIEW_OBSERVER_HPP

#if EDI_UI_INSTRUMENTATION
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <optional>
#include <vector>

class QAbstractItemModel;
class QJsonObject;
class QQuickItem;
class QQuickWindow;

namespace edi_app {

class ProjectViewModel;

// Passive GUI-thread observations of initialized series views and their actual models.
class SeriesViewObserver final : public QObject {
   public:
    explicit SeriesViewObserver(QQuickWindow& window, QObject* parent = nullptr);

    void writeHierarchy(const QList<QPointer<QQuickItem>>& page_buttons, const QJsonObject& active_state);
    void writeSnapshot(const char* event) const;
    void observeScanResults(ProjectViewModel& project);

   private:
    struct View {
        QString id;
        QPointer<QAbstractItemModel> model;
        QList<QMetaObject::Connection> connections;
    };
    struct CensusView {
        QString id;
        QString kind;
        QPointer<QQuickItem> item;
    };

    View& viewFor(QQuickItem& item);
    void observeModel(QAbstractItemModel& model, QQuickItem& item);
    void applyRowDigest(int row, std::optional<quint64> digest);

    QQuickWindow& window_;
    QHash<QQuickItem*, View> views_;
    QList<CensusView> census_;
    quint64 next_view_ = 0;
    std::vector<std::optional<quint64>> row_digests_;
    QByteArray index_digest_;
    qint64 results_generation_ = 0;
    QMetaObject::Connection results_connection_;
};

}  // namespace edi_app
#endif

#endif  // EDI_APP_SERIES_VIEW_OBSERVER_HPP
