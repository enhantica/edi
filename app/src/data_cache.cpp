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
    const auto memory = static_cast<qint64>(edi::online::cache_size());
    show(memory);
    // In a browser Clear also removes the kept copies no tab holds: they count too, measured once the browser's
    // eviction has finished, unless a later refresh or a clear has begun meanwhile.
    const int generation = ++generation_;
    QPointer<DataCache> self(this);
    edi_app::web_data_cache::evict([self, memory, generation] {
        if (!self || self->generation_ != generation) return;
        edi_app::web_data_cache::measure({}, [self, memory, generation](qint64 kept) {
            if (self && self->generation_ == generation && kept > 0) self->show(memory + kept);
        });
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
    // The browser's kept copies no tab holds go too; the size is measured again once they have, and no measure begun
    // before counts.
    ++generation_;
    QPointer<DataCache> self(this);
    edi_app::web_data_cache::clear(digests, [self] {
        if (self) self->refresh();
    });
}

}  // namespace edi_app
