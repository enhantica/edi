// SPDX-License-Identifier: BSD-3-Clause
#include "file_families_list.hpp"

#include "edi/file_families.hpp"

namespace edi_app {

namespace {
QList<FileFamilyLine> listed(const std::vector<edi::FileFamily>& families) {
    QList<FileFamilyLine> list;
    for (const edi::FileFamily& family : families) {
        QStringList extensions;
        for (const std::string& extension : family.extensions) extensions.append(QString::fromStdString(extension));
        const QString name = QString::fromStdString(family.name);
        list.append({QString::fromStdString(family.key), name, extensions,
                     QStringLiteral("%1 (*%2)").arg(name, extensions.join(QStringLiteral(" *"))), family.available});
    }
    return list;
}
}  // namespace

QList<FileFamilyLine> FileFamilies::measured(const QString& sampleForm) const {
    const bool crystal = sampleForm == QLatin1String("single crystal");
    return listed(edi::measured_file_families(crystal ? edi::SampleFormEnum::SINGLE_CRYSTAL : edi::SampleFormEnum::POWDER));
}

QList<FileFamilyLine> FileFamilies::instrument() const { return listed(edi::instrument_file_families()); }

}  // namespace edi_app
