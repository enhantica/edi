// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

/// The cache of linked measured data (ADR-0130) as Preferences shows it: its size and Clear. The cache itself is
/// edi's core cache, shared with the command line and Python.
class DataCache : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /// The cache's size, "1.2 GB", as of the last refresh.
    Q_PROPERTY(QString size READ size NOTIFY sizeChanged)
    /// Nothing is cached: Clear has nothing to do.
    Q_PROPERTY(bool empty READ empty NOTIFY emptyChanged)

   public:
    explicit DataCache(QObject* parent = nullptr);
    QString size() const { return size_; }
    bool empty() const { return bytes_ == 0; }
    /// Hold the cache to its limit (least recently used entries go first), then measure it again.
    Q_INVOKABLE void refresh();
    /// Delete every cached file but those of the digests in `keep`, then measure again.
    Q_INVOKABLE void clear(const QStringList& keep = {});

   signals:
    void sizeChanged();
    void emptyChanged();

   private:
    void show(qint64 bytes);
    QString size_;
    qint64 bytes_ = -1;
    int generation_ = 0;
};

}  // namespace edi_app
