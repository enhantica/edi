// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_EXAMPLE_LIST_MODEL_HPP
#define EDI_APP_EXAMPLE_LIST_MODEL_HPP

#include <QHash>
#include <QVariantList>
#include <QVariantMap>

#include "row_table_model.hpp"

namespace edi_app {

// A tag's chip as the Examples list draws it (app/examples/tags.json): its label, its icon glyph and its colour in the
// light and the dark palette. A family or value the registry does not have gets a neutral chip labelled `fallback`.
struct TagChip {
    Q_GADGET
    QML_VALUE_TYPE(tagChipData)
    Q_PROPERTY(QString label MEMBER label CONSTANT)
    Q_PROPERTY(QString glyph MEMBER glyph CONSTANT)
    Q_PROPERTY(QString light MEMBER light CONSTANT)
    Q_PROPERTY(QString dark MEMBER dark CONSTANT)
    // Not its family's default option: drawn outlined, the default tinted (the owner, 2026-12-07).
    Q_PROPERTY(bool outlined MEMBER outlined CONSTANT)

   public:
    QString label, glyph, light, dark;
    bool outlined = false;
};
// One choice of a catalogue facet, including its displayed matching count.
struct FacetOption {
    Q_GADGET
    QML_VALUE_TYPE(facetOption)
    Q_PROPERTY(QString value MEMBER value CONSTANT)
    Q_PROPERTY(QString title MEMBER title CONSTANT)

   public:
    QString value, title;
};
// The chips one row of a catalogue draws side by side: their places in ExampleListModel's `chips`.
struct TagChipRow {
    Q_GADGET
    QML_VALUE_TYPE(tagChipRow)
    Q_PROPERTY(QList<int> places MEMBER places CONSTANT)

   public:
    QList<int> places;
    bool operator==(const TagChipRow&) const = default;
};
TagChip tagChip(const QString& family, const QString& value, const QString& fallback);
// The chip as a map for QML: label, glyph, light, dark and outlined.
QVariantMap tagChipMap(const TagChip& chip);
class ExampleOptions : public RowTableModel {
   public:
    explicit ExampleOptions(const QStringList& roles, QObject* parent)
        : RowTableModel(roles, parent) {}
    void publish(const QList<Row>& rows) { setTableRows(rows); }
};

// Bundled, curated metadata, filtered without changing the identity of an example.
class ExampleListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the session")
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(QString filterProperty READ filterProperty WRITE setFilterProperty NOTIFY
                   filterPropertyChanged)
    Q_PROPERTY(QString filterValue READ filterValue WRITE setFilterValue NOTIFY filterValueChanged)
    Q_PROPERTY(edi_app::RowTableModel* filterProperties READ filterProperties CONSTANT)
    Q_PROPERTY(edi_app::RowTableModel* filterOptions READ filterOptions CONSTANT)
    // The selectors' values (ExampleFilters' facets), all applied at once; changes
    // with every refresh, so the selectors' option lists follow the search and each other.
    Q_PROPERTY(int facetRevision READ facetRevision NOTIFY facetsChanged)
    // Each chip of the catalogue once, and which of them the rows shown draw side by side, each such set once: the widest
    // row is known from these (TagRowsWidth), without the chips of every row.
    Q_PROPERTY(QList<edi_app::TagChip> chips READ chips CONSTANT)
    Q_PROPERTY(QList<edi_app::TagChipRow> chipRows READ chipRows NOTIFY facetsChanged)
   public:
    // A catalogue entry that is not a bundled example (a tutorial, ADR-0064): its id, title and description, and its
    // tags as "family:value", which give its chips, in their order, and its values for the filters.
    struct Item {
        QString id, title, detail, origin;
        QStringList tags;
    };
    // The bundled examples.
    explicit ExampleListModel(QObject* parent);
    // Other items, filtered as the examples are.
    ExampleListModel(const QList<Item>& items, QObject* parent);
    static QStringList bundledIds();
    // A bundled example's title, its sample and origin as the list shows them; empty for an unknown id.
    Q_INVOKABLE QString titleOf(const QString& id) const;
    QString searchText() const { return search_text_; }
    QString filterProperty() const { return filter_property_; }
    QString filterValue() const { return filter_value_; }
    RowTableModel* filterProperties() { return &properties_; }
    RowTableModel* filterOptions() { return &options_; }
    void setSearchText(const QString& value);
    void setFilterProperty(const QString& value);
    void setFilterValue(const QString& value);
    Q_INVOKABLE QStringList propertyValues(const QString& exampleId,
                                           const QString& property) const;
    int facetRevision() const { return facet_revision_; }
    const QList<TagChip>& chips() const { return chips_; }
    const QList<TagChipRow>& chipRows() const { return chip_rows_; }
    // One selector's value, empty for all of them.
    Q_INVOKABLE QString facetFilter(const QString& key) const { return facet_filters_.value(key); }
    Q_INVOKABLE void setFacetFilter(const QString& key, const QString& value);
    // One selector's choices: "All …" first, then each value with how many entries the other filters leave have it.
    Q_INVOKABLE QList<edi_app::FacetOption> facetOptions(const QString& key) const;
    Q_INVOKABLE void clearFacets();
   signals:
    void searchTextChanged();
    void filterPropertyChanged();
    void filterValueChanged();
    void facetsChanged();

   private:
    struct Entry {
        QString id, sample, origin, detail, search;
        // A chip's outline: "1" for a value that is not its family's default (tagChip).
        QStringList tags, tag_icons, tag_colors, tag_dark_colors, tag_outlined;
        QHash<QString, QStringList> values;
        TagChipRow chips;  // its tags' places in chips_
    };
    void publishProperties();
    // Adds a chip for `family`'s `value`, once.
    static void addTag(Entry& entry, const QString& family, const QString& value, const QString& fallback);
    void refresh();
    void keep(Entry entry);
    void addItem(const Item& item);
    QList<Entry> entries_;
    QList<TagChip> chips_;
    QList<TagChipRow> chip_rows_;
    ExampleOptions properties_, options_;
    QString search_text_, filter_property_ = QStringLiteral("purpose"), filter_value_;
    QHash<QString, QString> facet_filters_;
    int facet_revision_ = 0;
    // Whether an entry passes the search and every facet filter but `except`'s.
    bool passes(const Entry& entry, const QStringList& words, const QString& except) const;
};
}  // namespace edi_app
#endif
