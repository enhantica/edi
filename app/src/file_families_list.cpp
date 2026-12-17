// SPDX-License-Identifier: BSD-3-Clause
#include "file_families_list.hpp"

#include <QStringList>
#include <QVariantMap>

#include "edi/file_families.hpp"

namespace edi_app {

namespace {
QVariantList listed(const std::vector<edi::FileFamily>& families) {
    QVariantList list;
    for (const edi::FileFamily& family : families) {
        QStringList extensions;
        for (const std::string& extension : family.extensions) extensions.append(QString::fromStdString(extension));
        const QString name = QString::fromStdString(family.name);
        list.append(QVariantMap{{QStringLiteral("key"), QString::fromStdString(family.key)},
                                {QStringLiteral("name"), name},
                                {QStringLiteral("extensions"), extensions},
                                {QStringLiteral("nameFilter"), QStringLiteral("%1 (*%2)").arg(name, extensions.join(QStringLiteral(" *")))},
                                {QStringLiteral("available"), family.available}});
    }
    return list;
}
}  // namespace

QVariantList FileFamilies::measured(const QString& sampleForm) const {
    const bool crystal = sampleForm == QLatin1String("single crystal");
    return listed(edi::measured_file_families(crystal ? edi::SampleFormEnum::SINGLE_CRYSTAL : edi::SampleFormEnum::POWDER));
}

QVariantList FileFamilies::instrument() const { return listed(edi::instrument_file_families()); }

}  // namespace edi_app
