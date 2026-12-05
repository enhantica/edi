// SPDX-License-Identifier: BSD-3-Clause
#include "data_cache.hpp"

#include <QLocale>

#include <string>
#include <vector>

#include "edi/online_link.hpp"

namespace edi_app {

DataCache::DataCache(QObject* parent) : QObject(parent) { refresh(); }

void DataCache::refresh() {
    const auto bytes = static_cast<qint64>(edi::online::cache_size());
    const QString next = QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
    if (next == size_) return;
    size_ = next;
    emit sizeChanged();
}

void DataCache::clear(const QStringList& keep) {
    std::vector<std::string> digests;
    for (const QString& digest : keep) digests.push_back(digest.toStdString());
    edi::online::clear_cache(digests);
    refresh();
}

}  // namespace edi_app
