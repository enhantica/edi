// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QPointer>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <array>
#include <functional>
#include <memory>

#include "collection_origin.hpp"
#include "data_file_types.hpp"
#include "edi/online_fetch.hpp"
#include "edi/online_index.hpp"
#include "edi/online_location.hpp"
#include "online_fetch.hpp"
#include "online_values.hpp"

class QNetworkAccessManager;
class QNetworkReply;

namespace edi_app {

class OnlineSourcesModel;

/// The rows of one search: the entries found, for the popup's results table.
class OnlineResultsModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the search")
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1, KindRole, NameRole, FormulaRole, SpaceGroupRole, HasCellRole,
        CellARole, CellBRole, CellCRole, CellAlphaRole, CellBetaRole, CellGammaRole,
        RadiationRole, TechniqueRole, InstrumentRole, SourceRole, ReferenceRole, ReferenceUrlRole, ReferenceStyledRole,
        DescriptionRole
    };
    Q_ENUM(Role)

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void assign(std::vector<edi::online::Entry> entries);
    /// More rows of the same search (a later chunk of a long COD answer).
    void append(std::vector<edi::online::Entry> entries);
    const edi::online::Entry* at(int row) const;
    const std::vector<edi::online::Entry>& entries() const { return entries_; }
    /// The journals' ISO 4 abbreviations by their normalised full name (journal_key); a journal not in the table
    /// shows its full name. Every row's reference is re-read.
    void setJournalAbbreviations(QHash<QString, QString> byName);
    /// The journal as the reference shows it: its abbreviation when the table holds it, else the name itself.
    QString journalShown(const std::string& journal) const;

signals:
    void countChanged();

private:
    std::vector<edi::online::Entry> entries_;
    QHash<QString, QString> journals_;
};

/// A short list of choices for the popup: the sources offering a kind (key = id, name), or a source's search fields
/// (key, hint). A model, as every list the pages bind (ADR-0015 §2).
class OnlineChoiceModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the search")
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role { KeyRole = Qt::UserRole + 1, NameRole, HintRole, OptionsRole };
    Q_ENUM(Role)
    struct Choice {
        QString key, name, hint;
        QStringList options{};  // a selector's values (radiation, technique); empty for a text field
    };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE int indexOfKey(const QString& key) const;
    Q_INVOKABLE QString keyAt(int row) const;
    Q_INVOKABLE QString hintAt(int row) const;
    Q_INVOKABLE QStringList optionsAt(int row) const;
    void assign(QList<Choice> choices);

signals:
    void countChanged();

private:
    QList<Choice> choices_;
};

/// The state of From online database… and From web address… (ADR-0068): the source chosen among those offering the
/// page's kind, that source's fields, the search and its results, and the download of a chosen entry's file. A collection source answers from
/// its `index.json`; COD from its query service, unless its URL is a local folder, which is read as a collection
/// (the test seam, OnlineSourcesModel). A download lands in a temporary file that the project's ordinary file
/// loaders then read, so online loading has no reader of its own.
class OnlineSearch : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the session")
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(edi_app::OnlineChoiceModel* sources READ sources CONSTANT)
    Q_PROPERTY(QString sourceId READ sourceId WRITE setSourceId NOTIFY sourceIdChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourceNameChanged)
    Q_PROPERTY(edi_app::OnlineChoiceModel* fields READ fields CONSTANT)
    Q_PROPERTY(edi_app::OnlineResultsModel* results READ results CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    /// How far the running download of a file is, empty when none runs.
    Q_PROPERTY(QString progress READ progress NOTIFY progressChanged)
    /// The share of that file downloaded, from 0 to 1; -1 when no file is downloading or its size is not known.
    Q_PROPERTY(double progressShare READ progressShare NOTIFY progressShareChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool unreachable READ unreachable NOTIFY unreachableChanged)
    Q_PROPERTY(QString alternativeId READ alternativeId NOTIFY alternativeIdChanged)
    Q_PROPERTY(QString alternativeName READ alternativeName NOTIFY alternativeNameChanged)
    Q_PROPERTY(bool searched READ searched NOTIFY searchedChanged)
    /// How many entries the search matched (-1 before an answer); the table may hold fewer while a long COD answer
    /// loads 100 at a time (moreAvailable, loadingMore, chunkError). Of these, `checked` were compared with the fields the
    /// service does not search itself, so the table can hold fewer.
    Q_PROPERTY(int total READ total NOTIFY totalChanged)
    Q_PROPERTY(int checked READ checked NOTIFY checkedChanged)
    Q_PROPERTY(bool moreAvailable READ moreAvailable NOTIFY moreAvailableChanged)
    Q_PROPERTY(bool loadingMore READ loadingMore NOTIFY loadingMoreChanged)
    Q_PROPERTY(QString chunkError READ chunkError NOTIFY chunkErrorChanged)

public:
    OnlineSearch(OnlineSourcesModel* sources, QObject* parent = nullptr);
    ~OnlineSearch() override;

    QString kind() const { return kind_; }
    void setKind(const QString& kind);
    OnlineChoiceModel* sources() const { return sources_model_; }
    QString sourceId() const { return source_id_; }
    void setSourceId(const QString& id);
    QString sourceName() const;
    QString progress() const { return progress_; }
    double progressShare() const { return progress_share_; }
    /// The search fields of the current source, ID first; the popup names each key.
    OnlineChoiceModel* fields() const { return fields_model_; }
    OnlineResultsModel* results() const { return results_; }
    bool busy() const { return busy_; }
    QString message() const { return message_; }
    /// What exactly failed behind `message`: a path or the server's answer.
    QString detail() const { return detail_; }
    bool unreachable() const { return unreachable_; }
    QString alternativeId() const { return alternative_id_; }
    QString alternativeName() const;
    bool searched() const { return searched_; }
    int total() const { return total_; }
    int checked() const { return searched_ ? total_ - static_cast<int>(pending_ids_.size()) : 0; }
    bool moreAvailable() const { return !pending_ids_.empty(); }
    bool loadingMore() const { return loading_more_; }
    QString chunkError() const { return chunk_error_; }

    /// A field's value for the next search; the fields are cleared when the source changes.
    Q_INVOKABLE void setField(const QString& key, const QString& value);
    Q_INVOKABLE QString field(const QString& key) const { return field_values_.value(key); }
    /// Search the current source with the field values; the results follow asynchronously.
    Q_INVOKABLE void search();
    /// Switch to the alternative source offered after an unreachable one, keeping the results empty.
    Q_INVOKABLE void useAlternative();
    /// Download the first file of a result into a temporary file; `fileReady` then carries it to the loaders
    /// with the project and the measured-data target the request was made for (null target: a new one).
    Q_INVOKABLE void load(int row, QObject* project, QObject* target);
    /// From web address…: find what `address` names and download it. One file comes as fileReady; a folder's files come
    /// together as filesReady.
    Q_INVOKABLE void loadAddress(const QString& address, QObject* project, QObject* target);
    /// Several measured data entries at once (owner, 2026-11-04): each downloaded and checked, then filesReady.
    Q_INVOKABLE void loadMany(const QList<int>& rows, QObject* project, QObject* target);
    /// Forget everything shown: results, message, the chosen source stays.
    Q_INVOKABLE void reset();
    /// The load window closed: the searches and downloads in flight neither write nor report.
    Q_INVOKABLE void cancelLoads();
    /// The number of the current request: a new search, a source or kind change, Clear and Cancel each change it.
    Q_INVOKABLE int generation() const { return generation_; }
    /// The next chunk of a long answer (also the retry after a failed one); nothing while one is loading.
    Q_INVOKABLE void loadMore();
    /// Reads the chosen collection's index ahead of a search, so the selectors (radiation, technique) offer its values.
    Q_INVOKABLE void prepare();
    /// The last search of this kind and source, for the app session: its fields and results come back, and
    /// rememberedSelection says which row was selected. False, with the popup empty, when there was none.
    Q_INVOKABLE bool recall();
    /// Forgets this kind and source's last search and empties the popup.
    Q_INVOKABLE void clear();
    /// The fields' values, by key, as the last search or recall left them.
    // The fields the form has values for; each value is field(key).
    Q_INVOKABLE QStringList fieldKeys() const;
    Q_INVOKABLE void rememberSelection(int row);
    Q_INVOKABLE int rememberedSelection() const;

signals:
    void kindChanged();
    void sourcesChanged();
    void sourceIdChanged();
    void sourceNameChanged();
    void progressChanged();
    void progressShareChanged();
    void fieldsChanged();
    void busyChanged();
    void messageChanged();
    void detailChanged();
    void unreachableChanged();
    void alternativeIdChanged();
    void alternativeNameChanged();
    void searchedChanged();
    void totalChanged();
    void checkedChanged();
    void moreAvailableChanged();
    void loadingMoreChanged();
    void chunkErrorChanged();
    /// A downloaded entry: its kind, the local file, the entry, and the request's authority: the project it was
    /// made for and its measured-data target (null when it was made for a new experiment, `newTarget` true; null
    /// with `newTarget` false when the target has gone since).
    void fileReady(const QString& kind, const QUrl& file, const edi_app::OnlineEntry& entry, QObject* project,
                   QObject* target, bool newTarget);
    /// Several downloaded measured data files, in the order chosen, for the project and experiment they were asked for.
    // `origins` names each file's collection entry and digest ({id, digest}), in the same order.
    void filesReady(const QList<QUrl>& files, QObject* project, QObject* target, const QList<edi_app::CollectionOrigin>& origins);

private:
    using Bytes = std::function<void(const QByteArray& bytes, const QString& error, bool unreachable)>;
    // A search answer, a listing or an index: at most the metadata bound unless the caller names the file's size.
    void fetch(const QUrl& url, const Bytes& done, std::uint64_t limit = edi::online::kMetadataBytes);
    void withIndex(const QStringList& bases, const std::function<void(const edi::online::Index*, const QString& error, bool unreachable)>& done);
    void fetchFrom(const QStringList& bases, const QString& path, const Bytes& done,
                   std::uint64_t limit = edi::online::kMetadataBytes, const std::function<void(qint64, qint64)>& progress = {});
    /// The progress line for `received` of `total` bytes of `name`, for the request `generation` started.
    void showProgress(int generation, const QString& name, qint64 received, qint64 total);
    void clearProgress();
    /// File `index` (from 1) of the `count` one download takes starts: named at once, before any byte has come.
    void startFile(int generation, const QString& name, int index, int count);
    // The file as the index records it now, when it was read again for it; none when the first record held.
    using Relisted = std::optional<edi::online::File>;
    // `entry`: the entry whose file it is, which a newly read index must still list it under; empty for any.
    void fetchChecked(const QStringList& bases, const QString& entry, const QString& path, long long bytes, const QString& digest, const QString& name,
                      const std::function<void(const QByteArray& bytes, const QString& error, bool unreachable, const Relisted& now)>& done);
    // Where a downloaded file came from, as the index that its bytes were checked against records it.
    static void relist(CollectionOrigin& origin, const Relisted& now);
    // Files of several downloads that one index lists as they were accepted: whole entries with every digest. Else the
    // load is refused, the collection having changed between two of them.
    void checkOneListing(const QStringList& bases, const QList<QUrl>& files, const QList<CollectionOrigin>& origins, const std::function<void()>& done);
    // A measured file into its own folder under `folder`, for both Load and Load N: on the desktop a web address's file
    // is streamed to disk and checked there; otherwise read within its size, checked and written. `done` gets the
    // written path, or why not and whether that was an outage.
    using Written = std::function<void(const QString& written, const QString& error, bool unreachable, const Relisted& now)>;
    void fetchToFile(const QStringList& bases, const QString& entry, const QString& path, long long bytes, const QString& digest,
                     const QString& name, const std::shared_ptr<QTemporaryDir>& folder, const Written& done);
    void finish(std::vector<edi::online::Entry> entries);
    /// Leaves every request under way: each is stopped where it is, its connection closed and its answer never read. The
    /// signs that it was loading go with it; busy is the caller's.
    int nextGeneration();
    void refreshSources();
    void refreshFields();
    /// The fields of the kind and source, with the selectors' values from `index` when it is a collection's.
    void buildFields(const edi::online::Index* index);
    /// The next up-to-100 ids of a long COD answer; `first` when none of them has been read yet.
    void loadChunk(int generation, bool first);
    std::vector<edi::online::Entry> codAnswer(const QByteArray& bytes) const;
    /// Leaves the long answer of the search before: its ids not loaded yet, its count and its error.
    void forgetPaging();
    /// The paging properties, told together after any of them moved.
    void pagingChanged();
    /// `named` keeps the message as it is: it begins with a file name, never capitalised.
    void fail(const QString& message, bool unreachable, bool named = false, const QString& detail = {});
    // A folder without a file edi can read; its files are named in `detail`.
    void failFolder(const FolderLeftOut& left);
    /// Refuses the entry `fields` for the download of its file `name` that ended with `problem`. `structure` is the linked
    /// structure the file holds, else empty; `listed` when the file is the only data file of a web folder.
    void refuseEntry(const OnlineEntry& fields, const QString& name, const QString& structure, const QString& problem,
                     bool unreachable, bool listed);
    /// Whether the only data file of a web folder, downloaded as `files`, holds what `target` measures, read on a worker:
    /// `ready` when it does, else the folder is refused.
    void checkOnlyFile(int generation, const std::shared_ptr<QList<QUrl>>& files, const QPointer<QObject>& target,
                       const std::function<void()>& ready);
    /// Keeps, of the downloaded `files` of a web folder or an entry and their `origins`, those that hold what the target
    /// measures, read on a worker. `gone_names` are the listed files that were not there. None left refuses the folder, one
    /// is delivered as a single file, and several are `ready`; the project is told which were left out.
    void sortFolderFiles(int generation, const std::shared_ptr<QList<QUrl>>& files, const std::shared_ptr<QList<CollectionOrigin>>& origins,
                         const QStringList& gone_names, const QPointer<QObject>& requestProject, const QPointer<QObject>& requestTarget,
                         const std::shared_ptr<QTemporaryDir>& folder, bool indexed, const std::function<void()>& ready);
    void setBusy(bool busy);
    /// The journal abbreviations, once per session, from the EasyDiffraction source when it is enabled.
    void loadJournals();
    // What the choices, the results and a remembered search belong to: the kind, the source and its addresses, which
    // Preferences can change while the source stays.
    QString catalogue() const;
    QUrl fileUrl(const QString& base, const QString& path) const;
    bool codService(const QString& url) const;
    /// Whether `id` is an enabled source offering the current kind.
    bool eligible(const QString& id) const;
    /// The locations a chosen file's path is read from: the source's, or one empty base for a web address.
    QStringList locations() const;
    /// Resolve a web address (edi::online::Resolve) and list what it names.
    void searchAddress(const QString& address, int generation);
    /// Download what the address was found to name, for the request loadAddress made.
    void loadFound(bool collection);
    /// The file `name` of a resolved address (`folder`: one of a folder's) as this kind loads it: its format, else empty.
    std::string webFormat(const std::string& name, bool folder) const;
    /// The files of a resolved folder that this kind would load, left out because edi does not save their names.
    QStringList unsavedNames(const edi::online::Location& location) const;
    /// The rows of a resolved address for this kind: each file, and for a folder of measured data one row of all.
    std::vector<edi::online::Entry> webEntries(const edi::online::Location& location) const;
    /// Download `files` for Load N datasets as; `ids` names each file's collection entry, in order. `folder` is the web
    /// folder whose row they all are, else empty. A `whole` folder or entry was chosen by its names alone, and what its
    /// files hold decides after the download; `indexed` when an index lists them.
    void downloadFiles(const std::vector<edi::online::File>& files, const QStringList& ids, const QString& folder, QObject* project, QObject* target,
                       bool whole = false, bool indexed = false);

    QPointer<OnlineSourcesModel> sources_;
    OnlineResultsModel* results_;
    OnlineChoiceModel* sources_model_;
    OnlineChoiceModel* fields_model_;
    QHash<QString, QString> field_values_;
    QNetworkAccessManager* network_ = nullptr;
    QString kind_ = QStringLiteral("structure");
    QString source_id_, message_, detail_, alternative_id_;
    QPointer<QObject> address_project_, address_target_;  // loadAddress
    QStringList unsaved_names_;  // unsavedNames of the address being loaded, told once its files are delivered
    QString progress_;
    double progress_share_ = -1;
    int progress_file_ = 0, progress_files_ = 0;
    bool busy_ = false, unreachable_ = false, searched_ = false;
    // What the load in flight is for; its end ends the load.
    QPointer<QObject> load_project_, load_target_;
    bool load_for_project_ = false, load_for_target_ = false;
    void ownLoad(QObject* project, QObject* target);
    bool gone() const;
    bool ended(int generation);
    std::array<QMetaObject::Connection, 3> load_watch_;
    int generation_ = 0;
    // The requests of the current generation; a new one stops them (nextGeneration).
    std::shared_ptr<FetchStop> stop_ = std::make_shared<FetchStop>();
    QHash<QString, std::shared_ptr<edi::online::Index>> indexes_;
    int index_asked_ = 0;             // the requests for an index so far
    QHash<QString, int> index_read_;  // which of them each index came from
    struct Remembered {
        QHash<QString, QString> fields;
        std::vector<edi::online::Entry> entries;
        int selected = -1;
        std::vector<std::string> pending;  // a long COD answer's ids not loaded yet
        int total = -1;
        QString base;
        edi::online::Query rest;
    };
    std::vector<std::string> pending_ids_;
    int total_ = -1;
    bool loading_more_ = false;
    // Whether the selectors offer the values of `catalogue_`. A Search or Clear stops prepare()'s request for them, and
    // then sees to them itself.
    bool choices_known_ = false;
    QString catalogue_;
    QString chunk_error_, chunk_base_;
    edi::online::Query chunk_rest_;
    QHash<QString, Remembered> memory_;  // per catalogue, the app session only
    bool journals_requested_ = false;
    // Each load request downloads into a folder of its own, which goes with a request that is refused or cancelled. Handed
    // to a loader, it is kept here while the app runs: the loader may read a file only after a dialog, and a later request
    // never overwrites it (edi ADR-0069 operations).
    std::vector<std::shared_ptr<QTemporaryDir>> delivered_folders_;
};

// Leaves out the files of a folder that the load's reader refuses as every one of `kinds`, on a worker. Each file's
// origin goes with it.
FolderLeftOut keep_folder_measurements(const std::vector<edi::DataKind>& kinds, QList<QUrl>& files, QList<CollectionOrigin>& origins);

}  // namespace edi_app
