// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_TAB_CONTENT_OBSERVER_HPP
#define EDI_APP_TAB_CONTENT_OBSERVER_HPP

#include <QJsonObject>

class QQuickItem;

namespace edi_app {

class ProjectViewModel;

#if EDI_UI_INSTRUMENTATION
struct TabContentSample {
    QString role;
    QJsonObject binding;
    QJsonObject source;
    QJsonObject payload;
};

// Each side of the content join reads the actual binding of the selected item. On the GUI thread
// read the accepted payload and on scene synchronization read the data its consumer holds.
TabContentSample sample_tab_content(QQuickItem& root, const QQuickItem* page_item,
                                   const ProjectViewModel& project, const QString& input,
                                   const QString& page, const QString& kind, bool consumed);
#endif

}  // namespace edi_app

#endif
