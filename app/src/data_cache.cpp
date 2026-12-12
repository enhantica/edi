// SPDX-License-Identifier: BSD-3-Clause
#include "data_cache.hpp"

#include <QLocale>
#include <QPointer>

#include <string>
#include <vector>

#include "edi/online_link.hpp"
#include "web_data_cache.hpp"

namespace edi_app {

DataCache::DataCache(QObject* parent) : QObject(parent) { refresh(); }

void DataCache::refresh() {
    // The cache is held to its limit here too, least recently used first, as each read of linked data holds it.
    edi::online::evict(edi::online::default_cache_limit, {});
    edi_app::web_data_cache::evict();  // the browser's kept copies, under their own limit
    const auto memory = static_cast<qint64>(edi::online::cache_size());
    show(memory);
    // In a browser Clear also removes the kept copies no tab holds: they count too, once measured, unless a later
    // refresh (a clear's) has measured again meanwhile.
    const int generation = ++generation_;
    QPointer<DataCache> self(this);
    edi_app::web_data_cache::measure({}, [self, memory, generation](qint64 kept) {
        if (self && self->generation_ == generation && kept > 0) self->show(memory + kept);
    });
}

void DataCache::show(qint64 bytes) {
    // A decimal point whatever the system's locale, as every number the app shows.
    const QString next = QLocale::c().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
    const bool wasEmpty = empty();
    bytes_ = bytes;
    if (empty() != wasEmpty) emit emptyChanged();
    if (next == size_) return;
    size_ = next;
    emit sizeChanged();
}

void DataCache::clear(const QStringList& keep) {
    std::vector<std::string> digests;
    for (const QString& digest : keep) digests.push_back(digest.toStdString());
    edi::online::clear_cache(digests);
    edi_app::web_data_cache::clear(digests);  // and the browser's kept copies no tab holds
    refresh();
}

}  // namespace edi_app
