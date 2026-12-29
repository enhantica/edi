// SPDX-License-Identifier: BSD-3-Clause
#include "file_places.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include "edi/file_families.hpp"
#include "edi/io.hpp"

namespace edi_app {
namespace {

QString say(const char* text) { return QCoreApplication::translate("FilePlaces", text); }

QString measured_data(const QString& name, LoadPlace place, bool any_text) {
    const bool here = place == LoadPlace::Experiments;  // its page has the Datasets group too
    if (any_text)
        return (here ? say("%1 may hold measured data. If it does, create an experiment, then load the file under Datasets.")
                     : say("%1 may hold measured data. If it does, create an experiment on the Experiment page, then load the "
                           "file under Datasets."))
            .arg(name);
    return (here ? say("%1 holds measured data. Create an experiment, then load the file under Datasets.")
                 : say("%1 holds measured data. Create an experiment on the Experiment page, then load the file under Datasets."))
        .arg(name);
}

bool holds_only_an_instrument(const QString& file) {
    QFile text(file);
    return text.open(QIODevice::ReadOnly) && edi::is_instrument_file_text(text.readAll().toStdString());
}

// A .cif, .mcif or .edi file.
QString model_file(const QString& file, const QString& name, const QString& suffix, LoadPlace place, FileAt at,
                   std::optional<edi::EdiTextKind> known) {
    const bool edi_file = suffix == QLatin1String("edi");
    if (edi_file && at == FileAt::Disk) {
        switch (known ? *known : edi_file_kind(file)) {
            case edi::EdiTextKind::Structure:
                return place == LoadPlace::Structures
                           ? QString()
                           : say("%1 holds a structure. On the Structure page, choose From file… under Load structure.").arg(name);
            case edi::EdiTextKind::Experiment:
                if (place == LoadPlace::Experiments) return {};
                if (holds_only_an_instrument(file))
                    return say("%1 is an instrument file. On the Experiment page, choose From a file on this computer… under "
                               "Instrument file.")
                        .arg(name);
                return (place == LoadPlace::Datasets
                            ? say("%1 holds an experiment. Load it with Load experiment under Experiments.")
                            : say("%1 holds an experiment. On the Experiment page, load it with Load experiment."))
                    .arg(name);
            case edi::EdiTextKind::Other: break;
        }
        return {};
    }
    if (suffix == QLatin1String("mcif")) {
        if (place != LoadPlace::Structures)
            return say("%1 holds a structure. On the Structure page, choose From file… under Load structure.").arg(name);
        return at == FileAt::Disk ? QString()
                                  : say("%1 holds a structure, but a web address loads only .cif structures. Download the file, "
                                        "then choose From file… under Load structure.")
                                        .arg(name);
    }
    if (place == LoadPlace::Experiments) return {};
    if (place == LoadPlace::Structures)
        return edi_file ? say("%1 may hold a structure or an experiment, but a web address loads only .cif structures. Load an "
                              "experiment on the Experiment page. For a structure, download the file, then choose From file… "
                              "under Load structure.")
                              .arg(name)
                        : QString();
    if (edi_file)
        return say("%1 may hold a structure or an experiment. For a structure, choose From file… under Load structure on the "
                   "Structure page. For an experiment, use Load experiment on the Experiment page.")
            .arg(name);
    return say("%1 may hold a structure, an experiment or both. Use Load structure on the Structure page or Load experiment on "
               "the Experiment page.")
        .arg(name);
}

}  // namespace

edi::EdiTextKind edi_file_kind(const QString& file) {
    QFile text(file);
    if (!text.open(QIODevice::ReadOnly)) return edi::EdiTextKind::Other;
    return edi::edi_text_kind(text.readAll().toStdString());
}

WrongPlace wrong_place(const QString& file, LoadPlace place, FileAt at, std::optional<edi::EdiTextKind> known) {
    const QFileInfo info(file);
    const QString name = info.fileName(), suffix = info.suffix().toLower();
    if (name.compare(QLatin1String("project.edi"), Qt::CaseInsensitive) == 0) return {};
    if (suffix == QLatin1String("cif") || suffix == QLatin1String("mcif") || suffix == QLatin1String("edi"))
        return {model_file(file, name, suffix, place, at, known)};
    const edi::MeasuredFileType type = edi::measured_file_type(name.toStdString());
    if (type == edi::MeasuredFileType::None || place == LoadPlace::Datasets) return {};
    // A project can be one HDF5 file: what is wrong with it is said by its own reader.
    if (type == edi::MeasuredFileType::Hdf5 && place == LoadPlace::Project) return {};
    const bool any_text = QStringList{QStringLiteral("txt"), QStringLiteral("dat"), QStringLiteral("csv")}.contains(suffix);
    return {measured_data(name, place, any_text), any_text};
}

QString refusal_in_place(const QString& refusal, const QString& file, LoadPlace place, std::optional<edi::EdiTextKind> known) {
    const QString text = wrong_place(file, place, FileAt::Disk, known).text;
    return text.isEmpty() ? refusal : text;
}

bool copy_file_by_name(const std::string& from, const std::string& to) {
#if defined(__APPLE__)
    std::error_code error;
    return std::filesystem::copy_file(from, to, error) && !error;
#else
    return QFile::copy(QString::fromStdString(from), QString::fromStdString(to));
#endif
}

}  // namespace edi_app
