// SPDX-License-Identifier: BSD-3-Clause
#include "parameter_registry.hpp"

#include <QPointer>
#include <QScopeGuard>
#include <algorithm>
#include <tuple>

#include "edi/background_estimate.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/symmetry.hpp"
#include "irrep_label.hpp"
#include "parameter_item.hpp"
#include "project_editor.hpp"

namespace edi_app {

ParameterRegistry::ParameterRegistry(ProjectEditor& editor, QObject* parent) : QObject(parent), editor_(editor) {}

namespace {
std::vector<std::shared_ptr<const void>> background_rows(const edi::Project& project) {
    std::vector<std::shared_ptr<const void>> rows;
    for (const auto& experiment : project.experiments) {
        for (const auto& point : experiment->background) rows.push_back(point);
        for (const auto& term : experiment->background_terms) rows.push_back(term);
    }
    return rows;
}
}  // namespace

bool ParameterRegistry::backgroundReplaced(const edi::Project& project) const {
    return !std::ranges::equal(background_rows(project), background_rows_,
                               [](const std::shared_ptr<const void>& now, const std::weak_ptr<const void>& built) { return now == built.lock(); });
}

void ParameterRegistry::rebuild(edi::Project& project) {
    const auto rows = background_rows(project);
    background_rows_.assign(rows.begin(), rows.end());
    const QPointer<ParameterRegistry> receiver(this);
    const auto filePublication=beginFileText(project);
    const auto releaseFileText=qScopeGuard([receiver]{if(receiver)--receiver->file_text_publication_depth_;});
    QList<ParameterItem*> items;
    std::map<std::pair<const edi::Parameter*, std::string>, ParameterItem*> by_key;
    // Each block's place in its list (edi ADR-0017 §8).
    std::map<std::string, int> structure_index, experiment_index;
    for (std::size_t i = 0; i < project.structures.size(); ++i) {
        structure_index.emplace(project.structures[i]->name, static_cast<int>(i));
    }
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        experiment_index.emplace(project.experiments[i]->name, static_cast<int>(i));
    }
    // Each parameter's name in the .edi files, which an alias refers to it by.
    std::unordered_map<const edi::Parameter*, QString> names;
    for (const edi::NamedSlot& slot : edi::named_slots(project)) names.emplace(slot.parameter, QString::fromStdString(slot.unique_name));
    const edi::ActiveView view(project);  // the one view of what a disabled link hides
    struct ModeName {
        QString prefix, mode, tip;
    };
    using ModeId = std::tuple<std::string, std::string, std::string>;
    std::map<ModeId, ModeName> mode_names;
    std::map<QString, int> name_counts;
    const auto add_mode = [&](const ModeId& id, const std::string& full_label, const QString& type) {
        const auto parts = edi::split_mode_label(full_label);
        const auto label = QString::fromStdString(full_label);
        QStringList qualifiers;
        if (!parts.irrep.empty()) qualifiers << irrep_label(QString::fromStdString(parts.irrep + parts.direction));
        if (!parts.site.empty()) qualifiers << QString::fromStdString(parts.site);
        const QString mode = parts.mode.empty() ? QString::fromStdString(std::get<2>(id))
                                                : QString::fromStdString(parts.mode);
        const QString prefix = qualifiers.isEmpty() ? QString() : qualifiers.join(QStringLiteral(" · ")) + QStringLiteral(" ·");
        ++name_counts[prefix + mode];
        mode_names[id] = {prefix, mode, QStringLiteral("%1: %2").arg(type, label)};
    };
    for (const auto& structure : project.structures) {
        if (structure->mode_amplitudes.empty()) continue;
        for (const auto& mode : edi::magnetic_mode_labels(*structure)) {
            add_mode({structure->name.value(), "iso_magneticmode", mode.number}, mode.label, tr("Magnetic mode amplitude"));
        }
        try {
            for (const auto& mode : edi::distortion_mode_rows(*structure)) {
                if (mode.amplitude == nullptr) continue;
                const QString type = mode.type == "displacive"  ? tr("Displacive mode amplitude")
                                     : mode.type == "occupancy" ? tr("Occupancy mode amplitude")
                                                                : tr("Strain mode amplitude");
                add_mode({structure->name.value(), "iso_" + mode.type + "mode", mode.number}, mode.label, type);
            }
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) the Structure page reports the refusal
        }
    }
    for (auto& [id, name] : mode_names) {
        if (name_counts.at(name.prefix + name.mode) > 1) {
            name.tip += QStringLiteral("\n%1.%2.%3").arg(QString::fromStdString(std::get<0>(id)),
                                                             QString::fromStdString(std::get<1>(id)),
                                                             QString::fromStdString(std::get<2>(id)));
            name.mode += QStringLiteral(" · %1.%2.%3").arg(QString::fromStdString(std::get<0>(id)),
                                                            QString::fromStdString(std::get<1>(id)),
                                                            QString::fromStdString(std::get<2>(id)));
        }
    }
    for (const edi::ParameterEntry& entry : edi::parameter_entries(project)) {
        // A renamed block re-keys its items, so every constant an item carries stays true.
        const auto key = std::make_pair(static_cast<const edi::Parameter*>(entry.parameter),
                                        entry.path + '\n' + entry.block_name);
        auto found = by_key_.find(key);
        ParameterItem* item = nullptr;
        if (found != by_key_.end()) {
            item = found->second;
            by_key_.erase(found);
        } else {
            item = new ParameterItem(entry, editor_, this);
        }
        const auto& indices = entry.block_kind == "structure" ? structure_index : experiment_index;
        const auto place = indices.find(entry.block_name);
        item->setBlockIndex(place != indices.end() ? place->second : -1);
        item->setRefinable(entry.refinable);
        item->setHidden(!view.shown(entry.parameter));
        if (const auto named = names.find(entry.parameter); named != names.end()) item->setFullName(named->second);
        if (const auto mode = mode_names.find({entry.block_name, entry.category, entry.row_label}); mode != mode_names.end()) {
            item->setModeName(mode->second.prefix, mode->second.mode, mode->second.tip);
        }
        items.append(item);
        by_key.emplace(key, item);
    }
    // Each descriptor that is no parameter after the last row of its block's category, else at its block's end.
    for (const edi::DescriptorEntry& entry : edi::model_descriptors(project)) {
        const auto key = std::make_pair(static_cast<const edi::Parameter*>(nullptr),
                                        entry.path + '\n' + entry.block_name);
        auto found = by_key_.find(key);
        ParameterItem* item = nullptr;
        if (found != by_key_.end()) {
            item = found->second;
            by_key_.erase(found);
        } else {
            item = new ParameterItem(entry, editor_, this);
        }
        const auto& indices = entry.block_kind == "structure" ? structure_index : experiment_index;
        const auto place = indices.find(entry.block_name);
        item->setBlockIndex(place != indices.end() ? place->second : -1);
        // A hidden structure's descriptors are hidden with its parameters.
        item->setHidden(entry.block_kind == "structure" && project.structure_hidden(entry.block_name));
        const auto same_block = [&entry](const ParameterItem* other) {
            return other->blockKind().toStdString() == entry.block_kind &&
                   other->blockName().toStdString() == entry.block_name;
        };
        qsizetype at = -1;
        for (qsizetype i = 0; i < items.size(); ++i) {
            if (same_block(items[i]) && (at < 0 || items[i]->category().toStdString() == entry.category)) {
                at = i;
            }
        }
        items.insert(at < 0 ? items.size() : at + 1, item);
        by_key.emplace(key, item);
    }
    const bool changed = !by_key_.empty() || items != items_;
    QList<ParameterItem*> removed;
    for (const auto& [key, item] : by_key_) {
        removed.append(item);
    }
    items_ = items;
    by_key_ = std::move(by_key);
    by_parameter_.clear();
    for (ParameterItem* item : items_) {
        if (!item->isDescriptorValue()) {
            by_parameter_.emplace(item->parameter(), item);
        }
    }
    refreshElements(project);
    refreshFittability(project);
    refreshEstimated(project);
    if (!spelling_deferred_) refreshSpelling(project);
    refreshDefiniteness(project);
    if (changed) {
        emit itemsChanged();
    }
    for (ParameterItem* item : removed) {
        item->deleteLater();
    }
    if(receiver)receiver->finishFileText(filePublication,project);
}

void ParameterRegistry::refreshElements(const edi::Project& project) {
    // An atom-site parameter's element is its site's type symbol (edi ADR-0017 §8), which an edit changes
    // without changing the set of parameters: it is read again at every publish, never kept from a rebuild.
    // Likewise an ADP parameter's symbol and units, which follow its site's declared type.
    std::unordered_map<const edi::Parameter*, std::string> element;
    for (const auto& structure : project.structures) {
        for (const auto& site : structure->atom_sites) {
            for (const edi::Parameter* parameter :
                 {&site->fract_x, &site->fract_y, &site->fract_z, &site->occupancy, &site->adp_iso}) {
                element.emplace(parameter, site->type_symbol);
            }
            for (const auto& tensor : structure->atom_site_aniso) {
                if (tensor->id.value() == site->id.value()) {
                    for (const edi::Parameter* parameter : tensor->parameters()) {
                        element.emplace(parameter, site->type_symbol);
                    }
                }
            }
            // A moment's components name their site as its own parameters do (the owner, 2026-11-03).
            for (const auto& moment : structure->atom_site_moment) {
                if (moment->id.value() == site->id.value()) {
                    for (const edi::Parameter* parameter : moment->parameters()) {
                        element.emplace(parameter, site->type_symbol);
                    }
                }
            }
        }
        // A form factor's coefficients take the colour of the atom type they belong to.
        for (const auto& row : structure->magnetic_form_factors) {
            for (const edi::Parameter* parameter : row->parameters()) {
                element.emplace(parameter, row->id.value());
            }
        }
    }
    // An ADP's label and units for its site's declared type, from the dictionary's variants.
    const std::unordered_map<const edi::Parameter*, std::string> variants = edi::parameter_variants(project);
    // A phase's scale and texture take the colour of the structure they belong to, as its other parameters do, one
    // structure or several (the owner, 2026-11-17: the pickers and the table alike).
    std::unordered_map<const edi::Parameter*, int> phase;
    if (!project.structures.empty()) {
        std::unordered_map<std::string, int> place;
        int index = 0;
        for (const auto& structure : project.structures) {
            place.emplace(structure->name.value(), index++);
        }
        const auto owned = [&](const edi::ItemKey& structure_id, const edi::Parameter* parameter) {
            const auto found = place.find(structure_id.value());
            if (found != place.end()) {
                phase.emplace(parameter, found->second);
            }
        };
        for (const auto& experiment : project.experiments) {
            for (const auto& link : experiment->linked_structures) {
                owned(link->structure_id, &link->scale);
            }
            for (const auto& row : experiment->preferred_orientation) {
                owned(row->structure_id, &row->march_r);
                owned(row->structure_id, &row->march_random_fract);
            }
        }
    }
    for (ParameterItem* item : items_) {
        const auto site = element.find(item->parameter());
        item->setElementSymbol(site != element.end() ? QString::fromStdString(site->second) : QString());
        const auto owner = phase.find(item->parameter());
        item->setPhaseIndex(owner != phase.end() ? owner->second : -1);
        // A coefficient has the name and the units of its basis label from the start.
        if (item->isCoefficient()) continue;
        if (const auto variant = variants.find(item->parameter()); variant != variants.end()) {
            const std::string uid = item->uid().toStdString();
            item->setLabel(QString::fromStdString(edi::shown_label(uid, variant->second)),
                           QString::fromStdString(edi::units_label(uid, variant->second)));
            item->setVariant(QString::fromStdString(variant->second));
        } else if (!item->variant().isEmpty()) {
            // A variant the parameter no longer has (a doublet switched off) gives back the item's own label.
            const std::string uid = item->uid().toStdString();
            item->setLabel(QString::fromStdString(edi::label(uid)), QString::fromStdString(edi::units_label(uid)));
            item->setVariant(QString());
        }
    }
}

void ParameterRegistry::refreshRefinable(edi::Project& project) {
    // What the space group leaves refinable (edi ADR-0019) follows an edit of the space group or of a
    // site's Wyckoff position, which changes no set of parameters: it is read again at every publish, from
    // the categories the walk itself reads, so the two never disagree.
    // Every category the walk reads, experiments' too: an item missing here would turn refinable on the
    // next publish, so a live edit could add a parameter the table did not list before.
    std::unordered_map<const edi::Parameter*, bool> refinable;
    const auto note = [&refinable](const edi::Category& category) {
        for (const auto* fields : {&category.fields, &category.asymmetry}) {
            for (const edi::CategoryField& field : *fields) {
                refinable.emplace(field.parameter, field.refinable);
            }
        }
    };
    for (const auto& structure : project.structures) {
        for (const edi::Category& category : edi::structure_categories(*structure)) {
            note(category);
        }
    }
    for (const auto& experiment : project.experiments) {
        for (const edi::Category& category : edi::experiment_categories(*experiment)) {
            note(category);
        }
    }
    for (ParameterItem* item : items_) {
        if (item->isDescriptorValue()) {
            continue;  // shown read-only, never typed
        }
        const auto found = refinable.find(item->parameter());
        item->setRefinable(found == refinable.end() || found->second);
    }
}

void ParameterRegistry::refreshFittability(edi::Project& project) {
    // The marks crysta's rule gave each parameter at the last load or edit (edi ADR-0053); a descriptor row's value
    // as the model holds it now.
    std::unordered_map<std::string, double> values;
    for (const edi::DescriptorEntry& entry : edi::model_descriptors(project)) {
        values.emplace(entry.path + '\n' + entry.block_name, entry.value);
    }
    for (ParameterItem* item : items_) {
        if (item->isDescriptorValue()) {
            const auto found = values.find(item->path().toStdString() + '\n' + item->blockName().toStdString());
            if (found != values.end()) {
                item->setDescriptorValue(found->second);
            }
            continue;
        }
        const edi::Parameter& parameter = *item->parameter();
        // The show-filters' groups (edi ADR-0053 §7). A value crysta cannot vary yet goes with those this fit's data
        // cannot determine: symmetry allows both, and only this fit keeps them fixed.
        const int group = [&parameter] {
            switch (parameter.fit_blocker) {
                case edi::FitBlocker::Data:
                case edi::FitBlocker::Capability: return ParameterItem::NotMeasured;
                case edi::FitBlocker::Symmetry: return ParameterItem::BySymmetry;
                case edi::FitBlocker::Constraint: return ParameterItem::ByConstraint;
                case edi::FitBlocker::Descriptor: return ParameterItem::FixedSetting;
                case edi::FitBlocker::None: break;
            }
            return ParameterItem::NoGroup;
        }();
        item->setFittability(parameter.fit_blocker == edi::FitBlocker::None,
                             QString::fromStdString(parameter.fit_reason), group, parameter.fit_method_idle,
                             parameter.computed);
        item->setPlaceholder(parameter.placeholder);
    }
}

void ParameterRegistry::refreshEstimated(const edi::Project& project) {
    // An auto-mode background's values (ADR-0040) follow its mode, which an edit changes without changing the set of
    // parameters.
    std::unordered_set<const edi::Parameter*> estimated;
    for (const auto& experiment : project.experiments) {
        for (const edi::Parameter* parameter : edi::estimated_background_values(*experiment)) {
            estimated.insert(parameter);
        }
    }
    for (ParameterItem* item : items_) {
        item->setEstimated(estimated.contains(item->parameter()));
    }
}

void ParameterRegistry::publishValues() {
    for (ParameterItem* item : items_) {
        item->publishValue();
    }
    announceTexts();
}

void ParameterRegistry::announceTexts() {
    QSet<const QObject*> changed;
    for (ParameterItem* item : items_)
        if (item->takeTextChanged()) changed.insert(item);
    if (!changed.isEmpty()) emit textsChanged(changed);
}

void ParameterRegistry::refreshSpelling(const edi::Project& project) {
    // Widget formatting checks whether rounded inputs load. Rebuilding a current pattern here and
    // checking its rounded outputs repeated a full TOF calculation on the GUI thread after each edit.
    setSpelling(project, edi::shown_spelling(project));
}

void ParameterRegistry::setSpelling(const edi::Project& project, const edi::SaveSpelling& spelling) {
    const auto exact = edi::exact_parameters(spelling, project);  // one walk, not one per field
    for (ParameterItem* item : items_) {
        item->setSpelling(project.su_rule, spelling.all_exact || exact.contains(item->parameter()));
    }
}

void ParameterRegistry::applySpelling(edi::Project& project, const edi::SaveSpelling& spelling) {
    const QPointer<ParameterRegistry> receiver(this);
    const auto filePublication = beginFileText(project);
    const auto releaseFileText = qScopeGuard([receiver] { if (receiver) --receiver->file_text_publication_depth_; });
    setSpelling(project, edi::shown_spelling(project, spelling));
    for (ParameterItem* item : items_) {
        item->publish();
    }
    if (receiver) receiver->finishFileText(filePublication, project);
    if (receiver) receiver->announceTexts();
}

void ParameterRegistry::refreshDefiniteness(const edi::Project& project) {
    // A tensor with a negative eigenvalue is kept and shown red, each of its components naming why (the owner,
    // 2026-10-23).
    std::unordered_map<const edi::Parameter*, QString> warned;
    for (const edi::AdpDefinitenessWarning& warning : edi::adp_definiteness_warnings(project)) {
        const edi::AtomSiteAniso& tensor = *warning.tensor;
        for (const edi::Parameter* component : {&tensor.adp_11, &tensor.adp_22, &tensor.adp_33, &tensor.adp_12,
                                                &tensor.adp_13, &tensor.adp_23}) {
            warned[component] = QString::fromStdString(warning.message);
        }
    }
    for (ParameterItem* item : items_) {
        const auto found = warned.find(item->parameter());
        QString warning = found != warned.end() ? found->second : QString();
        if (warning.isEmpty()) {
            const auto fitted = fit_warnings_.find(item->path());
            if (fitted != fit_warnings_.end() && fitted->second.value == item->parameter()->value.get())
                warning = fitted->second.message;
        }
        item->setDomainWarning(warning);
    }
}

void ParameterRegistry::setFitWarnings(const edi::Project& project, std::map<QString, FitWarning> warnings) {
    if (warnings.empty() && fit_warnings_.empty()) return;
    fit_warnings_ = std::move(warnings);
    refreshDefiniteness(project);
}

void ParameterRegistry::publish(edi::Project& project) {
    const QPointer<ParameterRegistry> receiver(this);
    const auto filePublication=beginFileText(project);
    const auto releaseFileText=qScopeGuard([receiver]{if(receiver)--receiver->file_text_publication_depth_;});
    refreshElements(project);
    refreshRefinable(project);
    refreshFittability(project);
    refreshEstimated(project);
    if (!spelling_deferred_) refreshSpelling(project);
    refreshDefiniteness(project);
    for (ParameterItem* item : items_) {
        item->publish();
    }
    if(receiver)receiver->finishFileText(filePublication,project);
    // The deferred spelling is not here yet: the published pairs do not describe the project until it is.
    if (receiver && spelling_deferred_) receiver->file_text_publication_.reset();
    if (receiver) receiver->announceTexts();
}

std::shared_ptr<ParameterRegistry::FileTextPublication> ParameterRegistry::beginFileText(const edi::Project& project) noexcept {
    ++file_text_publication_depth_;file_text_publication_.reset();
    try {
    auto publication=std::make_shared<FileTextPublication>();
    publication->project=&project;publication->stamps=edi::work_stamps(project);publication->rule=project.su_rule;
    for(const auto& experiment:project.experiments)
        publication->calculations.emplace_back(experiment->computed_source,experiment->carried_calculation);
    file_text_publication_=publication;
    return publication;
    }catch(...){return {};} // Optional spelling evidence cannot veto ordinary publication.
}
bool ParameterRegistry::matchesFileText(const FileTextPublication& publication,const edi::Project& project) const {
    if(publication.project!=&project || publication.rule!=project.su_rule ||
        publication.calculations.size()!=project.experiments.size() || !edi::unchanged_since(project,publication.stamps))return false;
    for(std::size_t i=0;i<publication.calculations.size();++i) {
        const auto& experiment=*project.experiments[i];
        if(publication.calculations[i].first!=experiment.computed_source ||
            publication.calculations[i].second!=experiment.carried_calculation)return false;
    }
    return true;
}
void ParameterRegistry::finishFileText(const std::shared_ptr<FileTextPublication>& publication,const edi::Project& project) noexcept {
    if(!publication)return;
    try {
    // A nested successor may have published while this outer invocation still
    // wrote text afterward. Its pair is conservatively unavailable until republished.
    if(file_text_publication_!=publication){file_text_publication_.reset();return;}
    if(matchesFileText(*publication,project))publication->ready=true;
    }catch(...){publication->ready=false;}
}
bool ParameterRegistry::fileTextCurrent(const edi::Project& project) const noexcept {
    try {
    const auto publication=file_text_publication_;
    return file_text_publication_depth_==0 && publication && publication->ready && matchesFileText(*publication,project);
    }catch(...){return false;}
}
ParameterItem* ParameterRegistry::find(const edi::Parameter* parameter) const {
    const auto found = by_parameter_.find(parameter);
    return found != by_parameter_.end() ? found->second : nullptr;
}

QVariant parameter_role(const ParameterRegistry& registry, const void* parameter) {
    return QVariant::fromValue(
        static_cast<QObject*>(registry.find(static_cast<const edi::Parameter*>(parameter))));
}

}  // namespace edi_app
