// SPDX-License-Identifier: BSD-3-Clause
#include "example_list_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVariantMap>
#include <algorithm>
#include <utility>

#include "edi/display.hpp"

namespace edi_app {
namespace {
const QString unknown = QStringLiteral("__unknown__");
const QStringList keys{"purpose",        "fittingMode",  "facilities", "instruments",
                       "sampleForm",     "beamMode",     "probe",      "scatteringType",
                       "dimensionality", "polarisation", "structure"};
const QStringList titles{"Purpose",        "Fitting mode", "Facilities", "Instruments",
                         "Sample form",    "Beam mode",    "Probe",      "Scattering type",
                         "Dimensionality", "Polarisation", "Structure"};
const QStringList allTitles{"All purposes",     "All fitting modes",    "All facilities",
                            "All instruments",  "All sample forms",     "All beam modes",
                            "All probes",       "All scattering types", "All dimensionalities",
                            "All polarisations", "All structures"};
const QJsonObject& tagRegistry() {
    static const auto registry = [] {
        QFile file(QStringLiteral(":/edi/examples/tags.json"));
        if (!file.open(QIODevice::ReadOnly)) qFatal("Bundled tag registry is missing");
        QJsonParseError error;
        const auto result = QJsonDocument::fromJson(file.readAll(), &error).object();
        if (error.error != QJsonParseError::NoError || result.value("schema").toInt() != 1)
            qFatal("Invalid tag registry");
        return result;
    }();
    return registry;
}
QJsonObject tagDefinition(const QString& family, const QString& value) {
    return tagRegistry().value("tags").toObject().value(family).toObject().value(value).toObject();
}
QString normalize(const QString& text) {
    return text.normalized(QString::NormalizationForm_KD).toCaseFolded();
}
QString label(const QString& value) {
    if (value == unknown) return ExampleListModel::tr("Not specified");
    if (value == QLatin1String("__not_applicable__"))
        return QString::fromStdString(edi::option_label("experiment_type.polarisation", "."));
    if (value == QLatin1String("refinement")) return ExampleListModel::tr("Fitting");
    if (value == QLatin1String("simulation")) return ExampleListModel::tr("Simulation");
    if (value == QLatin1String("crystal")) return ExampleListModel::tr("Crystal structure");
    if (value == QLatin1String("magnetic")) return ExampleListModel::tr("Magnetic structure");
    if (value == QLatin1String("1d"))
        return QString::fromStdString(edi::option_label("experiment_type.dimensionality", "1d"));
    QString result = value;
    if (!result.isEmpty()) result[0] = result[0].toUpper();
    return result;
}
// An example's title is its sample and origin; an item's, its title alone.
QString entryTitle(const QString& sample, const QString& origin) {
    return origin.isEmpty() ? sample : sample + QStringLiteral(" · ") + origin;
}
const QStringList roles{"exampleId", "name",     "description", "sample",    "origin",
                        "detail",    "tagLabels", "tagIcons",   "tagColors", "tagDarkColors", "tagOutlined",
                        "variantIds", "variantLabels"};
// The bundled examples' entries in app/examples/metadata.json, by id.
const QJsonObject& catalogue() {
    static const auto examples = [] {
        QFile file(QStringLiteral(":/edi/examples/metadata.json"));
        if (!file.open(QIODevice::ReadOnly)) qFatal("Bundled example metadata is missing");
        const auto document = QJsonDocument::fromJson(file.readAll()).object();
        if (document.value("schema").toInt() != 1) qFatal("Invalid bundled example metadata schema");
        return document.value("examples").toObject();
    }();
    return examples;
}
QStringList strings(const QJsonArray& array) {
    QStringList result;
    for (const auto& item : array) result.append(item.toString());
    return result;
}
}  // namespace

TagChip tagChip(const QString& family, const QString& value, const QString& fallback) {
    auto definition = tagDefinition(family, value);
    // The core writes some values with a hyphen or an underscore where the registry has a space ("constant-wavelength",
    // "le_bail").
    if (definition.isEmpty())
        definition = tagDefinition(family, QString(value).replace(QLatin1Char('-'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' ')));
    const auto tones = tagRegistry().value("tones").toObject();
    const auto tone = tones.value(definition.value("tone").toString("neutral")).toObject();
    const QString icon = definition.value("icon").toString();
    return {definition.value("label").toString(fallback),
            icon.startsWith(QLatin1String("ed:")) ? icon : definition.value("glyph").toString(),
            tone.value("light").toString(), tone.value("dark").toString(),
            !definition.isEmpty() && !definition.value("default").toBool()};
}
QVariantMap tagChipMap(const TagChip& chip) {
    return {{QStringLiteral("label"), chip.label}, {QStringLiteral("glyph"), chip.glyph},
            {QStringLiteral("light"), chip.light}, {QStringLiteral("dark"), chip.dark},
            {QStringLiteral("outlined"), chip.outlined}};
}

QStringList ExampleListModel::bundledIds() {
    QFile index(QStringLiteral(":/edi/examples/index.txt"));
    if (!index.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(index.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}
QString ExampleListModel::rowOf(const QString& id) {
    const QString example = catalogue().value(id).toObject().value("variantOf").toString();
    return example.isEmpty() ? id : example;
}
QStringList ExampleListModel::listedIds() {
    QStringList ids = bundledIds();
    ids.removeIf([](const QString& id) { return rowOf(id) != id; });
    return ids;
}
void ExampleListModel::publishProperties() {
    QList<Row> properties;
    for (qsizetype i = 0; i < keys.size(); ++i)
        properties.append(
            {reinterpret_cast<const void*>(i + 1), {keys[i], tr(qPrintable(titles[i]))}});
    properties_.publish(properties);
}
void ExampleListModel::addTag(Entry& entry, const QString& family, const QString& value,
                              const QString& fallback) {
    const TagChip chip = tagChip(family, value, fallback);
    if (entry.tags.contains(chip.label)) return;
    entry.tags.append(chip.label);
    entry.tag_icons.append(chip.glyph);
    entry.tag_colors.append(chip.light);
    entry.tag_dark_colors.append(chip.dark);
    entry.tag_outlined.append(chip.outlined ? QStringLiteral("1") : QString());
}
ExampleListModel::ExampleListModel(const QList<Item>& items, QObject* parent)
    : RowTableModel(roles, parent),
      properties_({"value", "title"}, this),
      options_({"value", "title", "matchingCount"}, this) {
    publishProperties();
    for (const Item& item : items) addItem(item);
    refresh();
}
void ExampleListModel::addItem(const Item& item) {
    Entry entry;
    entry.id = item.id;
    entry.sample = item.title;
    entry.origin = item.origin;
    entry.detail = item.detail;
    entry.search = item.id + " " + item.title + " " + item.origin + " " + item.detail;
    for (const QString& tag : item.tags) {
        const qsizetype colon = tag.indexOf(QLatin1Char(':'));
        const QString family = colon < 0 ? QString() : tag.left(colon);
        const QString value = tag.mid(colon + 1).trimmed();
        addTag(entry, family, value, value);
        if (!keys.contains(family)) continue;
        QStringList& data = entry.values[family];
        if (!data.contains(value)) data.append(value);
        entry.search += " " + value + " " + label(value);
    }
    for (const auto& key : keys)
        if (entry.values.value(key).isEmpty()) entry.values.insert(key, {unknown});
    entry.search = normalize(entry.search + " " + entry.tags.join(' '));
    entries_.append(entry);
}
ExampleListModel::ExampleListModel(QObject* parent)
    : RowTableModel(roles, parent),
      properties_({"value", "title"}, this),
      options_({"value", "title", "matchingCount"}, this) {
    publishProperties();
    for (const auto& id : bundledIds()) {
        const auto metadata = catalogue().value(id).toObject();
        if (metadata.isEmpty()) qFatal("Bundled example has no metadata: %s", qPrintable(id));
        Entry entry;
        entry.id = id;
        entry.sample = strings(metadata.value("samples").toArray()).join(QStringLiteral(" / "));
        entry.origin = metadata.value("origin").toString();
        entry.detail = metadata.value("detail").toString();
        entry.search = id + " " + entry.sample + " " + entry.origin + " " + entry.detail + " " +
                       strings(metadata.value("searchAliases").toArray()).join(' ');
        const auto values = metadata.value("values").toObject();
        for (const auto& key : keys) {
            QStringList data;
            for (QString value : strings(values.value(key).toArray())) {
                value = value.trimmed();
                if (value.isEmpty()) value = unknown;
                if (!data.contains(value)) data.append(value);
                entry.search += " " + value + " " + label(value);
            }
            if (data.isEmpty()) data.append(unknown);
            entry.values.insert(key, data);
        }
        // The tags in page order: the Structure page's, the Experiment page's, then the Analysis page's (the owner,
        // 2026-12-07), as app/examples/tags.json lists its families.
        for (const QString& key : {QStringLiteral("structure"), QStringLiteral("sampleForm"), QStringLiteral("probe"),
                                   QStringLiteral("beamMode"), QStringLiteral("scatteringType"),
                                   QStringLiteral("purpose"), QStringLiteral("fittingMode")})
            for (const auto& value : entry.values.value(key))
                if (value != unknown) addTag(entry, key, value, label(value));
        entry.search = normalize(entry.search + " " + entry.tags.join(' '));
        entry.variant_of = metadata.value("variantOf").toString();
        entry.variant = metadata.value("variant").toString();
        entries_.append(entry);
    }
    // An example's row opens its variants, and the search finds the row by their words too.
    for (const Entry& variant : std::as_const(entries_)) {
        if (variant.variant_of.isEmpty()) continue;
        const auto example = std::find_if(entries_.begin(), entries_.end(),
                                          [&](const Entry& entry) { return entry.id == variant.variant_of; });
        if (example == entries_.end()) qFatal("Example %s is a variant of no bundled example", qPrintable(variant.id));
        example->variant_ids.append(variant.id);
        example->variant_labels.append(tr("Same data: %1").arg(variant.variant));
        example->search += " " + variant.search + " " + normalize(example->variant_labels.last());
    }
    refresh();
}
QStringList ExampleListModel::propertyValues(const QString& id, const QString& property) const {
    for (const auto& entry : entries_)
        if (entry.id == id) return entry.values.value(property);
    return {};
}
void ExampleListModel::setSearchText(const QString& value) {
    if (search_text_ == value) return;
    search_text_ = value;
    refresh();
    emit searchTextChanged();
}
void ExampleListModel::setFilterProperty(const QString& value) {
    if (!keys.contains(value) || filter_property_ == value) return;
    filter_property_ = value;
    const bool changed = !filter_value_.isEmpty();
    filter_value_.clear();
    refresh();
    emit filterPropertyChanged();
    if (changed) emit filterValueChanged();
}
void ExampleListModel::setFilterValue(const QString& value) {
    if (filter_value_ == value) return;
    if (!value.isEmpty()) {
        bool valid = false;
        for (const auto& entry : entries_)
            valid |= entry.values.value(filter_property_).contains(value);
        if (!valid) return;
    }
    filter_value_ = value;
    refresh();
    emit filterValueChanged();
}
QString ExampleListModel::titleOf(const QString& id) const {
    for (const auto& entry : entries_) {
        if (entry.id == id) {
            const QString title = entryTitle(entry.sample, entry.origin);
            return entry.variant.isEmpty() ? title : title + QStringLiteral(", ") + entry.variant;
        }
    }
    return {};
}

void ExampleListModel::refresh() {
    const auto words = normalize(search_text_)
                           .split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    QHash<QString, int> counts;
    int total = 0;
    QList<Row> rows;
    for (qsizetype i = 0; i < entries_.size(); ++i) {
        const auto& entry = entries_[i];
        if (!entry.variant_of.isEmpty()) continue;
        const auto values = entry.values.value(filter_property_);
        for (const auto& value : values)
            if (!counts.contains(value)) counts.insert(value, 0);
        if (!passes(entry, words, {})) continue;
        ++total;
        for (const auto& value : values) ++counts[value];
        if (!filter_value_.isEmpty() && !values.contains(filter_value_)) continue;
        rows.append(
            {reinterpret_cast<const void*>(i + 1),
             {entry.id, entryTitle(entry.sample, entry.origin),
              entry.tags.join(QStringLiteral(" · ")) + QStringLiteral(" · ") + entry.detail,
              entry.sample, entry.origin, entry.detail, entry.tags, entry.tag_icons, entry.tag_colors, entry.tag_dark_colors, entry.tag_outlined,
              entry.variant_ids, entry.variant_labels}});
    }
    QStringList choices = counts.keys();
    std::sort(choices.begin(), choices.end(), [](const QString& a, const QString& b) {
        return label(a).localeAwareCompare(label(b)) < 0;
    });
    // cppcheck-suppress intToPointerCast ; a key that names the first row and is never dereferenced
    QList<Row> options{{reinterpret_cast<const void*>(1),
                        {QString(),
                         tr(qPrintable(allTitles[keys.indexOf(filter_property_)])) +
                             QStringLiteral(" (%1)").arg(total),
                         total}}};
    for (qsizetype i = 0; i < choices.size(); ++i)
        options.append({reinterpret_cast<const void*>(i + 2),
                        {choices[i],
                         label(choices[i]) + QStringLiteral(" (%1)").arg(counts.value(choices[i])),
                         counts.value(choices[i])}});
    options_.publish(options);
    setTableRows(rows);
    ++facet_revision_;
    emit facetsChanged();
}
bool ExampleListModel::passes(const Entry& entry, const QStringList& words, const QString& except) const {
    if (!std::all_of(words.begin(), words.end(), [&](const QString& word) { return entry.search.contains(word); }))
        return false;
    for (auto it = facet_filters_.cbegin(); it != facet_filters_.cend(); ++it) {
        if (it.key() != except && !it.value().isEmpty() && !entry.values.value(it.key()).contains(it.value()))
            return false;
    }
    return true;
}
void ExampleListModel::setFacetFilter(const QString& key, const QString& value) {
    if (!keys.contains(key) || facet_filters_.value(key) == value) return;
    facet_filters_.insert(key, value);
    refresh();
}
void ExampleListModel::clearFacets() {
    facet_filters_.clear();
    refresh();
}
QList<edi_app::FacetOption> ExampleListModel::facetOptions(const QString& key) const {
    const auto words = normalize(search_text_).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    QHash<QString, int> counts;
    int total = 0;
    for (const auto& entry : entries_) {
        if (!entry.variant_of.isEmpty() || !passes(entry, words, key)) continue;
        ++total;
        for (const auto& value : entry.values.value(key))
            if (value != unknown) ++counts[value];
    }
    QStringList choices = counts.keys();
    std::sort(choices.begin(), choices.end(), [](const QString& a, const QString& b) {
        return label(a).localeAwareCompare(label(b)) < 0;
    });
    const qsizetype index = keys.indexOf(key);
    QList<FacetOption> out{{QString(), (index < 0 ? QString() : tr(qPrintable(allTitles[index]))) +
                                       QStringLiteral(" (%1)").arg(total)}};
    for (const auto& value : choices)
        out.append({value, label(value) + QStringLiteral(" (%1)").arg(counts.value(value))});
    return out;
}
}  // namespace edi_app
