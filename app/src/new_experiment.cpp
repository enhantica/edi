// SPDX-License-Identifier: BSD-3-Clause
// Create experiment's dialog (edi ADR-0149): what it collects, and the one step Create makes of it. The files are read by
// the load routes of project_view_model.cpp, for an experiment that is not in the project.
#include "project_view_model.hpp"
#include "background.hpp"
#include "file_places.hpp"

#include "edi/data_load.hpp"
#include "edi/instrument_file.hpp"

#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QRegularExpression>
#include <QScopedValueRollback>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <utility>

namespace edi_app {

// ---- its target ----

int ProjectViewModel::loadIndex(const ExperimentViewModel* experiment) const {
    if (isNewTarget(experiment)) return static_cast<int>(new_->base->experiments.size()) - 1;
    return static_cast<int>(experiment_models_.indexOf(experiment));
}

ExperimentViewModel* ProjectViewModel::loadTarget(int index) const {
    if (loading_new_ > 0 && new_)
        return index >= 0 && index == static_cast<int>(new_->base->experiments.size()) - 1 ? new_->model : nullptr;
    return experiment_models_.value(index);
}

void ProjectViewModel::noteRoute(std::function<bool()> again, const QList<QUrl>& files, const CollectionOrigin& origin) {
    if (loading_new_ == 0 || !new_ || load_entries_ != 1) return;
    new_->again = std::move(again);
    new_->again_files = {{}, origin};
    for (const QUrl& file : files) new_->again_files.files.append(file.toLocalFile());
}

void ProjectViewModel::renewBase() {
    if (!new_) return;
    auto base = std::make_shared<edi::Project>(*project_);
    base->experiments.push_back(newExperiment());
    base->adopt_experiments();
    new_->base = std::move(base);
}

void ProjectViewModel::makeNewTarget() {
    renewBase();
    ExperimentViewModel* const before = new_->model;
    const std::shared_ptr<edi::Project> held = new_->shown;
    new_->shown = std::make_shared<edi::Project>(*new_->base);
    new_->shown->adopt_experiments();
    new_->model = new ExperimentViewModel(savedFileFunction(), *new_->shown, new_->shown->experiments[new_->shown->experiments.size() - 1],
                                          *this, *registry_, this);
    // It reads its project until it is deleted.
    if (before != nullptr) {
        connect(before, &QObject::destroyed, this, [held] {});
        before->deleteLater();
    }
    new_->matched = {{QString(), edi::detector_angle(*new_->base->experiments[new_->base->experiments.size() - 1])}};
    announceNew();
}

void ProjectViewModel::openNewExperiment() {
    if (retired_) return;
    closeNew(false);
    new_ = std::make_unique<NewExperiment>();
    makeNewTarget();
    emit newExperimentValuesChanged();
}

bool ProjectViewModel::cancelNewExperiment() {
    if (new_ && new_->creating && !(pending_load_ && pending_load_->for_new)) return false;
    closeNew(false);
    return true;
}

void ProjectViewModel::stopNewExperimentWait() {
    if (!new_ || !new_->waits) return;
    new_->waits.reset();
    announceNew();
}

void ProjectViewModel::forgetNewExperiment() { closeNew(false); }

void ProjectViewModel::closeNew(bool created) {
    if (!new_) return;
    const QPointer<ProjectViewModel> self(this);
    const std::unique_ptr<NewExperiment> gone = std::move(new_);
    connect(gone->model, &QObject::destroyed, this, [held = gone->shown] {});
    gone->model->deleteLater();
    if (pending_load_ && pending_load_->for_new) dropDataLoad();
    if (self && !retired_) announceNew();
    if (created && gone->data)
        for (const QString& text : std::as_const(gone->data->left_out))
            if (self && !retired_) emit message(text);
    if (self && !retired_ && created && !gone->notes.isEmpty()) emit information(gone->notes.join(QLatin1Char('\n')));
    if (self && !retired_) emit newExperimentClosed(created);
}

void ProjectViewModel::noteLeftOut(const QObject* target, const QList<QUrl>& files, const QString& text) {
    if (!new_ || target == nullptr || target != new_->model) {
        emit message(text);
        return;
    }
    QStringList paths;
    for (const QUrl& file : files) paths.append(file.toLocalFile());
    paths.sort();
    if (new_->listed.first != paths) new_->listed = {paths, {}};
    if (!new_->listed.second.contains(text)) new_->listed.second.append(text);
}

void ProjectViewModel::announceNew() {
    const NewShown now{.target = newExperimentTarget(),
                       .instrument_file = newExperimentInstrumentFile(),
                       .instrument_refusal = newExperimentInstrumentRefusal(),
                       .data_file = newExperimentDataFile(),
                       .data_refusal = newExperimentDataRefusal(),
                       .refusal = newExperimentRefusal(),
                       .data_count = newExperimentDataCount(),
                       .holds_files = newExperimentHoldsFiles(),
                       .ready = newExperimentReady(),
                       .waiting = newExperimentWaiting()};
    const NewShown before = std::exchange(shown_new_, now);
    const QPointer<ProjectViewModel> self(this);
    const auto tell = [&](bool changed, void (ProjectViewModel::*signal)()) {
        if (changed && self && !retired_) emit (this->*signal)();
    };
    tell(now.target != before.target, &ProjectViewModel::newExperimentTargetChanged);
    tell(now.instrument_file != before.instrument_file, &ProjectViewModel::newExperimentInstrumentFileChanged);
    tell(now.instrument_refusal != before.instrument_refusal, &ProjectViewModel::newExperimentInstrumentRefusalChanged);
    tell(now.data_file != before.data_file, &ProjectViewModel::newExperimentDataFileChanged);
    tell(now.data_count != before.data_count, &ProjectViewModel::newExperimentDataCountChanged);
    tell(now.data_refusal != before.data_refusal, &ProjectViewModel::newExperimentDataRefusalChanged);
    tell(now.refusal != before.refusal, &ProjectViewModel::newExperimentRefusalChanged);
    tell(now.holds_files != before.holds_files, &ProjectViewModel::newExperimentHoldsFilesChanged);
    tell(now.ready != before.ready, &ProjectViewModel::newExperimentReadyChanged);
    tell(now.waiting != before.waiting, &ProjectViewModel::newExperimentWaitingChanged);
}

void ProjectViewModel::refuseNew(const QString& refusal) {
    if (!new_) return;
    new_->creating = false;
    new_->load = 0;
    new_->refusal = refusal;
    announceNew();
}

QString ProjectViewModel::shownFile(const ChosenFiles& chosen) {
    const CollectionOrigin& origin = chosen.origin;
    const QString first = chosen.files.value(0);
    // A downloaded file is known by where it came from, not by its temporary copy.
    if (chosen.files.size() == 1) return !origin.url.isEmpty() ? origin.url : !origin.id.isEmpty() ? QFileInfo(first).fileName() : first;
    if (!origin.folder.isEmpty()) return origin.folder;
    return origin.id.isEmpty() && origin.url.isEmpty() ? QFileInfo(first).absolutePath() : QString();
}

namespace {
// A reason under the row that names `path`: "The file" in it, not the path once more.
QString of_the_file(QString reason, const QString& path) {
    if (path.isEmpty()) return reason;
    const QString file = QRegularExpression::escape(path) + QStringLiteral("(?!\\.?[\\w/-])");
    const QRegularExpression named(QStringLiteral("(?:the )?(?:data |instrument )?file '?%1'?|^'?%1'?|'%1'").arg(file));
    for (QRegularExpressionMatch match = named.match(reason); match.hasMatch(); match = named.match(reason))
        reason.replace(match.capturedStart(), match.capturedLength(), match.capturedStart() == 0 ? QStringLiteral("The file") : QStringLiteral("the file"));
    return reason;
}
}  // namespace

void ProjectViewModel::refuseNewData(const QString& refusal) {
    const QStringList& files = new_->again_files.files;
    new_->data_refusal = files.size() == 1 ? of_the_file(refusal, files.front()) : refusal;
    // At Create the files were accepted before: they stay chosen, so that Create can be pressed again.
    const bool chosen = !new_->creating && (!new_->again_files.files.isEmpty() || !new_->again_files.origin.folder.isEmpty());
    if (chosen) new_->refused_data = new_->again_files;
    const bool dropped = chosen && new_->data;
    if (dropped) new_->data.reset();
    const QPointer<ProjectViewModel> self(this);
    announceNew();
    if (dropped && self && !retired_) emit newExperimentFilled(false);
}

void ProjectViewModel::refuseNewInstrument(const QString& path, const QString& refusal) {
    new_->instrument_refusal = of_the_file(refusal, path);
    new_->refused_instrument = path;
    const bool dropped = new_->instrument != nullptr;
    new_->instrument.reset();
    new_->instrument_path.clear();
    new_->banks.clear();
    new_->notes.clear();
    const QPointer<ProjectViewModel> self(this);
    announceNew();
    if (dropped && self && !retired_) emit newExperimentFilled(false);
}

// ---- the instrument file ----

const std::vector<ProjectViewModel::ReadPreview>* ProjectViewModel::newPatterns() const {
    if (pending_load_ && pending_load_->for_new && pending_load_->matching) return &pending_load_->previews;
    return new_ && new_->data ? &new_->data->previews : nullptr;
}

QList<int> ProjectViewModel::newExperimentBlocks() const {
    const std::vector<ReadPreview>* patterns = newPatterns();
    QList<int> blocks;
    for (int k = 0; k < (patterns ? static_cast<int>(patterns->size()) : 1); ++k) blocks.append(-k - 1);
    return blocks;
}

std::vector<std::pair<QString, std::optional<double>>> ProjectViewModel::patternBanks(const std::vector<ReadPreview>& previews) {
    std::vector<std::pair<QString, std::optional<double>>> banks;
    banks.reserve(previews.size());
    for (const ReadPreview& preview : previews)
        banks.emplace_back(preview.bank + preview.bank_file, edi::detector_angle(*preview.experiment));
    return banks;
}

edi::BraggPdExperiment ProjectViewModel::newWithFiles() const {
    edi::BraggPdExperiment experiment =
        new_ && new_->data ? edi::BraggPdExperiment(*new_->data->previews.front().experiment) : newExperiment();
    if (new_ && new_->instrument && !new_->banks.empty())
        if (const std::optional<std::string>& bank = new_->banks.front())
            edi::load_initial_instrument(experiment, *new_->instrument, *bank);
    return experiment;
}

QStringList ProjectViewModel::newExperimentStatedItems() const {
    QStringList items;
    if (!new_ || !new_->instrument || new_->banks.empty()) return items;
    const std::optional<std::string>& bank = new_->banks.front();
    if (!bank) return items;
    edi::BraggPdExperiment experiment = newExperiment();
    edi::forget_essential_values(experiment);
    edi::load_initial_instrument(experiment, *new_->instrument, *bank);
    for (const edi::EssentialValue& value : edi::essential_values(experiment))
        if (value.known) items.append(QString::fromStdString(value.item));
    return items;
}

void ProjectViewModel::applyNewInstrument(std::vector<ReadPreview>& previews) const {
    for (std::size_t k = 0; k < previews.size(); ++k) {
        edi::BraggPdExperiment experiment(*previews[k].experiment);
        if (new_->instrument && k < new_->banks.size())
            if (const std::optional<std::string>& bank = new_->banks[k])
                edi::load_initial_instrument(experiment, *new_->instrument, *bank);
        previews[k].missing = edi::missing_essential_values(experiment);
    }
}

bool ProjectViewModel::chooseNewInstrument(const QString& path, const std::shared_ptr<const edi::InstrumentFile>& file,
                                           const QList<int>& blocks, const QStringList& banks) {
    const std::vector<ReadPreview>* patterns = newPatterns();
    const bool matching = pending_load_ && pending_load_->for_new && pending_load_->matching;
    std::vector<std::optional<std::string>> chosen(patterns ? patterns->size() : 1);
    QStringList notes;
    try {
        for (qsizetype i = 0; i < blocks.size(); ++i) {
            const auto at = static_cast<std::size_t>(-blocks[i] - 1);
            if (blocks[i] >= 0 || at >= chosen.size()) return false;
            const std::string name = banks[i].toStdString();
            chosen[at] = name;
            edi::BraggPdExperiment tried = patterns ? edi::BraggPdExperiment(*(*patterns)[at].experiment) : newExperiment();
            edi::load_initial_instrument(tried, *file, name);
            for (const edi::InstrumentBank& bank : file->banks) {
                const QString note = QString::fromStdString(bank.note);
                if (bank.name == name && !note.isEmpty() && !notes.contains(note)) notes.append(note);
            }
        }
    } catch (const std::exception& refusal) {
        const QPointer<ProjectViewModel> self(this);
        const QString reason = QString::fromUtf8(refusal.what());
        if (matching) dropDataLoad();  // data whose banks were not matched are not chosen
        if (self && new_) refuseNewInstrument(path, reason);
        return true;  // the dialog says why
    }
    new_->matched = patterns ? patternBanks(*patterns) : decltype(new_->matched){{QString(), edi::detector_angle(newExperiment())}};
    new_->instrument = file;
    new_->instrument_path = path;
    new_->refused_instrument.reset();
    new_->instrument_refusal.clear();
    new_->refusal.clear();
    new_->banks = std::move(chosen);
    new_->notes = std::move(notes);
    const QPointer<ProjectViewModel> self(this);
    announceNew();
    if (!self || !new_) return true;
    if (!matching) {
        emit newExperimentFilled(true);
        return true;
    }
    if (!pending_load_ || !pending_load_->matching) return true;
    PendingLoad pending = std::move(*pending_load_);
    pending_load_.reset();
    pending.matching = false;
    const NewLoad fresh(*this);
    askNewLoad(std::move(pending), {});
    return true;
}

// ---- its data ----

QString ProjectViewModel::checkChosenFiles(const QStringList& files, const std::shared_ptr<std::vector<edi::DataPlace>>& read,
                                           const std::shared_ptr<std::vector<edi::DataPlace>>& chosen) {
    const auto refused = [](const QString& file, const QString& reason) {
        return tr("%1 cannot be used: %2. Choose it again.").arg(QFileInfo(file).fileName(), reason);
    };
    for (const QString& file : files) {
        const std::string path = file.toStdString();
        try {
            if (chosen) {
                const auto known = std::ranges::find(*chosen, path, &edi::DataPlace::path);
                if (known == chosen->end()) continue;
                if (const std::string reason = edi::changed_file(*known); !reason.empty())
                    return refused(file, QString::fromStdString(reason));
                read->push_back(*known);
            } else {
                read->push_back(edi::data_place(path, {}, {}));
            }
        } catch (const std::exception& problem) {
            return refused(file, QString::fromUtf8(problem.what()));
        }
    }
    return {};
}

// A route that makes its plan without a first phase.
bool ProjectViewModel::planNewLoad(LoadPlan plan) {
    if (pending_load_ && !pending_load_->for_new) {
        announceRefused(tr("Other data is still being loaded: try again once it is done"));
        return false;
    }
    dropDataLoad();
    if (!new_ || retired_) return false;
    ScanCopy copy = std::move(new_->copy);
    PendingLoad pending;
    load_serial_ = load_serial_ == std::numeric_limits<int>::max() ? 1 : load_serial_ + 1;
    pending.id = load_serial_;
    pending.for_new = true;
    pending.again = new_->again;
    pending.chosen = new_->again_files;
    pending.copy = std::move(copy);
    pending.cancelled = std::make_shared<std::atomic<bool>>(false);
    pending.read_files = std::make_shared<std::vector<edi::DataPlace>>();
    if (const QString refusal = checkChosenFiles(pending.chosen.files, pending.read_files,
                                                 new_->creating && new_->data ? new_->data->files : nullptr);
        !refusal.isEmpty()) {
        announceRefused(refusal);
        return false;
    }
    QList<QUrl> files;
    for (const QString& file : std::as_const(pending.chosen.files)) files.append(QUrl::fromLocalFile(file));
    pending.uploads = WebFiles::heldBy(files);
    const std::vector<PatternKey> patterns = plannedPatterns(plan);
    for (std::size_t k = 0; k < plan.produced.size(); ++k) {
        if (plan.produced[k] >= plan.next->experiments.size()) continue;
        ReadPreview preview{patterns[k], std::make_shared<const edi::BraggPdExperiment>(*plan.next->experiments[plan.produced[k]]), {}, {}};
        previewRegions(preview);
        pending.previews.push_back(std::move(preview));
    }
    pending.stored_copy = !plan.linked;
    pending.plan = std::move(plan);
    const int id = pending.id;
    pending_load_ = std::move(pending);
    started_load_ = id;
    emit loadingDataChanged();
    // Not in this call, whose caller has yet to read the load's number.
    QMetaObject::invokeMethod(
        this,
        [this, id] {
            if (retired_ || !new_ || !pending_load_ || pending_load_->id != id) return;
            PendingLoad planned = std::move(*pending_load_);
            pending_load_.reset();
            const NewLoad fresh(*this);
            newLoadRead(std::move(planned), {});
        },
        Qt::QueuedConnection);
    return true;
}

void ProjectViewModel::refuseNewLoad(PendingLoad pending, const QString& refusal) {
    const QPointer<ProjectViewModel> self(this);
    pending.copy.release();
    emit loadingDataChanged();
    endLoadWork();
    if (!self || retired_) return;
    setLastError(refusal);
    announceLoadRefused(pending.id, refusal);
    if (self) emit dataLoadSettled(pending.id, false);
}

void ProjectViewModel::newLoadRead(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes) {
    if (!new_) return;
    // Each file is read into an experiment of its own, so one that failed leaves the others' previews.
    for (const auto& [reader, outcome] : outcomes) {
        if (outcome.error.isEmpty() && outcome.preview_error.isEmpty()) continue;
        refuseNewLoad(std::move(pending), outcome.error.isEmpty()
                                              ? outcome.preview_error
                                              : refusal_in_place(outcome.error, QString::fromStdString(reader), LoadPlace::Datasets));
        return;
    }
    if (pending.previews.empty()) return refuseNewLoad(std::move(pending), projectChangedWhileRead());
    const auto banks = patternBanks(pending.previews);
    if (!new_->instrument || banks == new_->matched) return askNewLoad(std::move(pending), std::move(outcomes));
    if (banks.size() == 1 && new_->instrument->banks.size() == 1) {
        new_->matched = banks;
        new_->banks = {new_->instrument->banks.front().name};
        return askNewLoad(std::move(pending), std::move(outcomes));
    }
    // The match was for other banks: asked again before anything else, and Create waits for a new press.
    pending.copy.release();
    pending.plan.reset();
    pending.matching = true;
    pending_load_ = std::move(pending);
    endLoadWork();
    if (new_ && new_->creating) refuseNew(tr("The data have other detector banks now. Match them, then press Create again."));
    if (new_) emit newExperimentBanksAsked();
}

void ProjectViewModel::askNewLoad(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes) {
    try {
        applyNewInstrument(pending.previews);
    } catch (const std::exception& refusal) {
        return refuseNewLoad(std::move(pending), QString::fromUtf8(refusal.what()));
    }
    DataLoadQuestion question = dataLoadQuestionFor(pending);
    if (new_->creating && new_->data) {
        const NewExperiment::Data& data = *new_->data;
        const auto same = [](const ReadPreview& now, const ReadPreview& then) {
            return now.pattern.at == then.pattern.at && now.bank == then.bank && now.bank_file == then.bank_file &&
                   now.missing.size() <= then.missing.size() && now.regions == then.regions;
        };
        const bool answered = std::ranges::equal(pending.previews, data.previews, same) && (!question.linkable || data.linkable) &&
                              std::ranges::all_of(question.essentials, [&data](const DataLoadEssential& value) {
                                  return data.asked.contains(value.item);
                              });
        if (answered) {
            // The first pattern's own fields are the dialog's, whose values serve every pattern that shares a field with it.
            LoadAnswer answer = data.answer;
            const ReadPreview& first = pending.previews.front();
            for (const DataLoadAnswer& value : std::as_const(new_->values))
                answer.essentials.append(DataLoadAnswer{essentialKey(first, value.item.toStdString()), value.value});
            LoadChoices choices = choicesFrom(pending, answer);
            choices.own = new_->own;
            choices.instrument = new_->instrument;
            for (std::size_t k = 0; k < pending.previews.size() && k < new_->banks.size(); ++k)
                if (const std::optional<std::string>& bank = new_->banks[k]) choices.banks[pending.previews[k].pattern] = *bank;
            // The dialog's fields are those of the first pattern's bank, in every file, and of the patterns a file gives no bank.
            const auto matched = [&](std::size_t k) { return k < new_->banks.size() ? new_->banks[k] : std::nullopt; };
            for (std::size_t k = 0; k < pending.previews.size(); ++k) {
                const ReadPreview& preview = pending.previews[k];
                if (preview.bank == first.bank && matched(k) == matched(0) &&
                    edi::detector_angle(*preview.experiment) == edi::detector_angle(*first.experiment))
                    choices.own_for.insert(preview.pattern);
            }
            return proceedDataLoad(std::move(pending), std::move(outcomes), std::move(choices));
        }
        pending.copy.release();
        refuseNew(tr("The data are not as they were when their options were chosen. Choose them again, then press Create."));
        if (!new_) return;
    }
    pending.plan.reset();
    if (!question.active) {
        LoadAnswer defaults;
        return keepNewLoad(std::move(pending), question, defaults);
    }
    pending.asking = true;
    pending.text.clear();
    pending_load_ = std::move(pending);
    data_load_question_ = std::move(question);
    endLoadWork();
    emit dataLoadQuestionChanged();
}

void ProjectViewModel::keepNewLoad(PendingLoad pending, const DataLoadQuestion& question, const LoadAnswer& answer) {
    if (!new_) return;
    const QPointer<ProjectViewModel> self(this);
    const int id = pending.id;
    NewExperiment::Data data;
    data.load = std::move(pending.again);
    data.uploads = std::move(pending.uploads);
    data.previews = std::move(pending.previews);
    data.answer = answer;
    for (const DataLoadEssential& value : question.essentials) data.asked.insert(value.item);
    data.linkable = question.linkable;
    data.files = std::move(pending.read_files);
    data.chosen = std::move(pending.chosen);
    data.chosen.files.removeDuplicates();
    QStringList paths = data.chosen.files;
    paths.sort();
    if (paths == new_->listed.first) data.left_out = new_->listed.second;
    new_->data = std::move(data);
    new_->refused_data.reset();
    new_->data_refusal.clear();
    new_->refusal.clear();
    emit loadingDataChanged();
    endLoadWork();
    if (self && !retired_) announceNew();
    if (self && !retired_) emit newExperimentFilled(false);
    // Not in this call, as for every load: who answered its question starts to wait for its end now.
    if (self && !retired_)
        QMetaObject::invokeMethod(this, [this, id] { if (!retired_) emit dataLoadSettled(id, true); }, Qt::QueuedConnection);
}

// ---- Create ----

bool ProjectViewModel::createNewExperiment(const QList<DataLoadAnswer>& values, const QList<DataLoadAnswer>& typed) {
    if (!new_ || new_->creating || !newExperimentReady()) return false;
    if (new_->waits) return true;
    const QPointer<ProjectViewModel> self(this);
    setAdjusting(false);  // while a slider is held no calculation decides a change
    if (!self || retired_ || !new_) return false;
    QString refusal;
    {
        // The assistant's own press of Create is no other edit still under way: it is the one this makes.
        const bool pressed = widget_creation_input_ && !widget_creation_input_->consumed &&
                             widget_creation_input_->expected.kind == CreationAction::Kind::ExperimentAppend;
        const QScopedValueRollback executing(widget_input_executing_, widget_input_executing_ || pressed);
        refusal = userEditsShownFit() ? shownFitEditRefusal() : editReadinessRefusal(false);
    }
    if (refusal.isEmpty() && fitHoldsProject()) refusal = tr("The project cannot be edited while a fit is running");
    if (refusal.isEmpty() && pending_load_) refusal = tr("Other data is still being loaded: try again once it is done");
    // The assistant's press is answered in this call, so it does not wait.
    const bool waits = editUndecided() && !widget_creation_input_;
    if (refusal.isEmpty() && editUndecided() && !waits)
        refusal = tr("The last change is still being calculated: try again once it is done");
    if (refusal.isEmpty() && !canCreateExperiment()) refusal = tr("A scan project fits its one template experiment");
    if (!refusal.isEmpty()) {
        refuseNew(refusal);
        return false;
    }
    if (waits) {
        // Goes on by itself then, unless the dialog was cancelled.
        new_->waits = std::make_shared<bool>(true);
        new_->refusal.clear();
        whenEditsDecided([self, press = std::weak_ptr(new_->waits), values, typed] {
            const auto own = press.lock();
            if (!self || !own || !self->new_ || self->new_->waits != own) return;
            self->new_->waits.reset();
            self->createNewExperiment(values, typed);
            if (self && !self->retired_) self->announceNew();
        });
        announceNew();
        return true;
    }
    // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
    auto& asked = *new_;
    asked.creating = true;
    asked.values = values;
    asked.own = ownFields(typed);
    asked.settling_refusal.clear();
    asked.refusal.clear();
    asked.data_refusal.clear();
    announceNew();
    if (!self || !new_) return false;
    if (new_->data) {
        new_->load = 0;
        renewBase();  // the project may have changed since the files were chosen
        const std::function<bool()> load = new_->data->load;
        const bool started = load && load();
        if (!self || !new_) return false;
        if (started) new_->load = started_load_;
        else refuseNew(new_->data_refusal.isEmpty() ? last_error_ : QString());
        return started;
    }
    bool made = false;
    {
        const NewLoad fresh(*this);
        made = createExperiment(typed);
    }
    if (!self || retired_ || !new_) return made;
    if (!made) {
        refuseNew(std::exchange(new_->data_refusal, {}));
        return false;
    }
    if (!edit_calculation_) {
        closeNew(true);
        return true;
    }
    // Its calculation may refuse the instrument file: the step then goes back, and the dialog stays with its choices.
    edit_calculation_->told.push_back([self](const QString& reason) {
        if (!self || !self->new_ || !self->new_->creating) return;
        if (reason.isEmpty()) self->closeNew(true);
        else self->refuseNew(reason);
    });
    return true;
}

ProjectViewModel::OwnFields ProjectViewModel::ownFields(const QList<DataLoadAnswer>& typed) const {
    OwnFields own;
    for (const edi::EssentialValue& held : edi::essential_values(newWithFiles())) {
        const auto of_item = [&held](const DataLoadAnswer& value) { return value.item.toStdString() == held.item; };
        const auto field = std::ranges::find_if(new_->values, of_item);
        if (field != new_->values.end()) {
            if (field->value != held.value || std::ranges::any_of(typed, of_item)) own.emplace_back(held.item, field->value);
        } else if (const auto value = std::ranges::find_if(typed, of_item); value != typed.end()) {
            own.emplace_back(held.item, value->value);
        } else if (!new_->values.isEmpty() && held.known && held.present && !(held.optional && held.value == 0)) {
            own.emplace_back(held.item, std::nullopt);
        }
    }
    return own;
}

std::vector<std::pair<std::string, double>> ProjectViewModel::newAnswers(edi::BraggPdExperiment& experiment, const OwnFields& own,
                                                                         std::vector<std::pair<std::string, double>> answers) {
    if (own.empty()) return answers;
    const auto of_item = [](const auto& list, const std::string& item) {
        return std::ranges::find_if(list, [&item](const auto& entry) { return entry.first == item; });
    };
    std::vector<std::pair<std::string, double>> written;
    for (const edi::EssentialValue& held : edi::essential_values(experiment)) {
        if (const auto field = of_item(own, held.item); field != own.end()) {
            if (field->second) written.emplace_back(held.item, *field->second);
        } else if (held.known) {
            if (held.present && !(held.optional && held.value == 0)) written.emplace_back(held.item, held.value);
        } else if (const auto answer = of_item(answers, held.item); answer != answers.end()) {
            written.push_back(*answer);
        }
    }
    edi::forget_essential_values(experiment);
    return written;
}

std::vector<std::pair<std::string, double>> ProjectViewModel::takeNewFields(edi::BraggPdExperiment& experiment, const LoadChoices& choices,
                                                                            PatternKey pattern,
                                                                            std::vector<std::pair<std::string, double>> answers) {
    pattern = choices.previewed(std::move(pattern));
    if (const auto bank = choices.banks.find(pattern); choices.instrument && bank != choices.banks.end())
        edi::load_initial_instrument(experiment, *choices.instrument, bank->second);
    return newAnswers(experiment, choices.own_for.contains(pattern) ? choices.own : OwnFields(), std::move(answers));
}

void ProjectViewModel::settleNewLoad(int load, bool loaded) {
    if (!new_ || !new_->creating || load == 0 || load != new_->load) return;
    if (loaded) closeNew(true);
    else refuseNew(new_->data_refusal.isEmpty() ? new_->settling_refusal : QString());
}

std::shared_ptr<ProjectViewModel::StepExtra> ProjectViewModel::loadExtra() const {
    if (loading_new_ == 0) return nullptr;
    auto extra = std::make_shared<StepExtra>();
    extra->created = extra->loaded = true;
    extra->shown_experiment = currentExperimentIndex();
    return extra;
}

edi::Footprint ProjectViewModel::loadFootprint() const {
    return loading_new_ == 0 ? edi::Footprint::loaded() : edi::Footprint::document() | edi::Footprint::loaded();
}

}  // namespace edi_app
