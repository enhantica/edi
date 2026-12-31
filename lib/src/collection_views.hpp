// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <string_view>
#include <vector>

#include "edi/model.hpp"
#include "edi/validation.hpp"

// The R15 collection protocol's binding-plane view structs. A view is a borrowed descriptor
// over ONE live ItemVec inside its owning model object — never a snapshot: every operation
// resolves the live vector through the owner at call time. Lifetime is the binding layer's
// contract: the Python wrapper of a view keeps its owner's wrapper alive via
// nb::keep_alive<0,1> at the returning property, and each query iterator keeps its view alive
// the same way; items ride shared_ptr, so they carry their own lifetime. These are struct
// DEFINITIONS only — registration (and every nb::class_ option, including the four item
// classes' nb::is_weak_referenceable extras) lives in bindings.cpp.

namespace edi::views {

template <typename Owner, typename T, typename KeyClass>
struct KeyedView;

// The default admission rule of a keyed collection: every item is admitted.
template <typename Owner, typename T, typename KeyClass>
void validate_insert(const KeyedView<Owner, T, KeyClass>& /*view*/, const T& /*item*/) {}

// Keyed collection view (structures/name, experiments/name, atom_sites/id). KeyClass is the
// class the key field is declared on (ExperimentBase for BraggPdExperiment).
template <typename Owner, typename T, typename KeyClass>
struct KeyedView {
    Owner* owner;
    ItemVec<T> Owner::* member;
    ItemKey KeyClass::* key;  // The id the collection owns (ADR-0016)

    ItemVec<T>& vec() const { return owner->*member; }
    const std::string& key_of(const T& item) const { return (item.*key).value(); }

    // String lookup resolves the LAST match (the anchor's `_rebuild_index` dict overwrite —
    // plan seam row 2's composition rule); mutation verbs use find_first below.
    std::ptrdiff_t find_last(const std::string& name) const {
        const ItemVec<T>& items = vec();
        for (std::ptrdiff_t i = static_cast<std::ptrdiff_t>(items.size()) - 1; i >= 0; --i) {
            if (key_of(*items[static_cast<std::size_t>(i)]) == name) return i;
        }
        return -1;
    }
    // `add`-replacement and `remove` act on the FIRST match (the anchor's
    // `__setitem__`/`__delitem__` front scans).
    std::ptrdiff_t find_first(const std::string& name) const {
        const ItemVec<T>& items = vec();
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (key_of(*items[i]) == name) return static_cast<std::ptrdiff_t>(i);
        }
        return -1;
    }
    // The item set_item replaces under `name`: an empty name counts as the collection's own.
    std::ptrdiff_t place_of(const std::string& name) const {
        const std::string wanted = KeyTraits<T>::canonical(name);
        const ItemVec<T>& items = vec();
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (KeyTraits<T>::canonical(key_of(*items[i])) == wanted)
                return static_cast<std::ptrdiff_t>(i);
        }
        return -1;
    }
    // Insert or replace in place under `name`. A file calibration is installed on a new experiment.
    void set_item(const std::string& name, std::shared_ptr<T> item) {
        validate_insert(*this, *item);  // per-collection admission (ADL; a no-op by default)
        ItemVec<T>& items = vec();
        if (const std::ptrdiff_t place = place_of(name); place >= 0) {
            const auto i = static_cast<std::size_t>(place);
            if constexpr (std::is_same_v<T, BraggPdExperiment>) {
                if (items[i].get() != item.get() &&
                    (has_instrument_calibration(*items[i]) || has_instrument_calibration(*item))) {
                    throw std::invalid_argument("experiment '" + KeyTraits<T>::canonical(name) +
                                                "': add a new experiment for an instrument calibration");
                }
            }
            items.replace_at(i, std::move(item));
            return;
        }
        items.push_back(std::move(item));
    }
};

// After an admitted change to a collection's items (ADL; a no-op by default). The relation
// collections re-mark the project's parameters through crysta (bindings.cpp).
template <typename Owner, typename T, typename KeyClass>
void after_change(const KeyedView<Owner, T, KeyClass>& /*view*/) {}

using StructuresView = KeyedView<Project, Structure, Structure>;
using ExperimentsView = KeyedView<Project, BraggPdExperiment, ExperimentBase>;
using AtomSitesView = KeyedView<Structure, AtomSite, AtomSite>;
using AtomSiteAnisoView = KeyedView<Structure, AtomSiteAniso, AtomSiteAniso>;
using AtomSiteMomentView = KeyedView<Structure, AtomSiteMoment, AtomSiteMoment>;
using MagneticFormFactorView = KeyedView<Structure, MagneticFormFactor, MagneticFormFactor>;
using PrefOrientsView = KeyedView<ExperimentBase, PrefOrient, PrefOrient>;
using SampleBroadeningView = KeyedView<ExperimentBase, SampleBroadening, SampleBroadening>;
using MicrostructureShapeView = KeyedView<ExperimentBase, MicrostructureShape, MicrostructureShape>;
using SizeCoefficientsView = KeyedView<ExperimentBase, SizeCoefficient, SizeCoefficient>;
using StrainCoefficientsView = KeyedView<ExperimentBase, StrainCoefficient, StrainCoefficient>;
using LinkedStructuresView = KeyedView<ExperimentBase, LinkedStructure, LinkedStructure>;
using AliasesView = KeyedView<Project, ParameterAlias, ParameterAlias>;
using ConstraintsView = KeyedView<Project, ParameterConstraint, ParameterConstraint>;
void after_change(const AliasesView& view);
void after_change(const AtomSitesView& view);
void after_change(const AtomSiteAnisoView& view);
void after_change(const AtomSiteMomentView& view);
// ADR-0134: a dataset added, removed or replaced leaves the membership rows true and the experiment files distinct.
void after_change(const ExperimentsView& view);
void after_change(const ConstraintsView& view);
void after_change(const LinkedStructuresView& view);

// A moment row is admitted only when its key names one of the structure's atom sites (the
// loader's rule).
inline void validate_insert(const AtomSiteMomentView& view, const AtomSiteMoment& row) {
    const ItemVec<AtomSite>& sites = view.owner->atom_sites;
    const bool named = std::any_of(sites.begin(), sites.end(),
                                   [&](const auto& site) { return site->id.value() == row.id.value(); });
    if (!named) {
        fail_domain("structure '" + view.owner->name.value() + "'", "moment-site",
                    "_atom_site_moment.label '" + row.id.value() + "' names no atom site");
    }
}

// A texture row is admitted only when its key names one of the experiment's linked structures
// (the loader's rule), before it is installed; one link without an id admits any key.
inline void validate_insert(const PrefOrientsView& view, const PrefOrient& row) {
    const ItemVec<LinkedStructure>& links = view.owner->linked_structures;
    const bool one_unnamed = links.size() == 1 && links.front()->structure_id.empty();
    const bool named = std::any_of(links.begin(), links.end(), [&](const auto& link) {
        return link->structure_id.value() == row.structure_id.value();
    });
    const std::string linked = links.size() == 1 ? links.front()->structure_id.value() : std::string();
    for (const int& index : {row.index_h, row.index_k, row.index_l}) {
        if (index > kPreferredOrientationAxisBound || index < -kPreferredOrientationAxisBound) {
            fail_domain("experiment '" + view.owner->name + "'", "preferred-orientation-domain",
                        "a texture axis component exceeds the Miller-index bound " +
                            std::to_string(kPreferredOrientationAxisBound));  // review-4 F2
        }
    }
    if (row.structure_id.empty() || (!one_unnamed && !named)) {
        fail_domain("experiment '" + view.owner->name + "'", "preferred-orientation-structure",
                    "_preferred_orientation.structure_id '" + row.structure_id +
                        "' does not name the linked structure '" + linked + "'");
    }
}

// A size and strain row, or a coefficient, is admitted only when its structure is one the experiment links (the
// loader's rule, ADR-0129).
inline void require_broadening_link(const ExperimentBase& experiment, const std::string& id, std::string_view category) {
    const bool named = std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                                   [&](const auto& link) {
                                       return datablock_key(link->structure_id.value(), "structure") ==
                                              datablock_key(id, "structure");
                                   });
    if (!named) {
        fail_domain("experiment '" + experiment.name + "'", "sample-broadening-structure",
                    "_" + std::string(category) + ".structure_id '" + id + "' is not a structure the experiment links");
    }
}
inline void validate_insert(const SampleBroadeningView& view, const SampleBroadening& row) {
    require_broadening_link(*view.owner, row.structure_id.value(), microstructure::kCategory);
}
inline void validate_insert(const MicrostructureShapeView& view, const MicrostructureShape& row) {
    require_broadening_link(*view.owner, row.structure_id.value(), microstructure::kShapeCategory);
}
inline void validate_insert(const SizeCoefficientsView& view, const SizeCoefficient& row) {
    require_broadening_link(*view.owner, row.structure_id.value(), microstructure::kSizeCoefficientCategory);
}
inline void validate_insert(const StrainCoefficientsView& view, const StrainCoefficient& row) {
    require_broadening_link(*view.owner, row.structure_id.value(), microstructure::kStrainCoefficientCategory);
}

// Lazy query iterator over the live storage (plan seam row 5): index-based and bounds-checked at
// every step, so it is well-defined under mutation like upstream's generators and never
// dereferences a stale position. Carries no Python state — the keep_alive chain to the view is
// installed at the binding.
enum class IterMode { Keys, Values, Items };

template <typename Owner, typename T, typename KeyClass>
struct KeyedIter {
    KeyedView<Owner, T, KeyClass> view{};
    IterMode mode = IterMode::Keys;
    std::size_t index = 0;
};

using StructuresIter = KeyedIter<Project, Structure, Structure>;
using ExperimentsIter = KeyedIter<Project, BraggPdExperiment, ExperimentBase>;
using AtomSitesIter = KeyedIter<Structure, AtomSite, AtomSite>;
using AtomSiteAnisoIter = KeyedIter<Structure, AtomSiteAniso, AtomSiteAniso>;
using AtomSiteMomentIter = KeyedIter<Structure, AtomSiteMoment, AtomSiteMoment>;
using MagneticFormFactorIter = KeyedIter<Structure, MagneticFormFactor, MagneticFormFactor>;
using PrefOrientsIter = KeyedIter<ExperimentBase, PrefOrient, PrefOrient>;
using SampleBroadeningIter = KeyedIter<ExperimentBase, SampleBroadening, SampleBroadening>;
using MicrostructureShapeIter = KeyedIter<ExperimentBase, MicrostructureShape, MicrostructureShape>;
using SizeCoefficientsIter = KeyedIter<ExperimentBase, SizeCoefficient, SizeCoefficient>;
using StrainCoefficientsIter = KeyedIter<ExperimentBase, StrainCoefficient, StrainCoefficient>;
using LinkedStructuresIter = KeyedIter<ExperimentBase, LinkedStructure, LinkedStructure>;
using AliasesIter = KeyedIter<Project, ParameterAlias, ParameterAlias>;
using ConstraintsIter = KeyedIter<Project, ParameterConstraint, ParameterConstraint>;

// Positional live view over the background (R12 committed `id` -> list position, so it is not a
// keyed category; internal-only registration).
struct BackgroundView {
    ExperimentBase* experiment;
    ItemVec<LineSegment>& vec() const { return experiment->background; }
};

// The experiment's `_background_estimate` settings (ADR-0040).
struct BackgroundEstimateView {
    ExperimentBase* experiment;
};

struct BackgroundIter {
    ExperimentBase* experiment = nullptr;
    std::size_t index = 0;
};

}  // namespace edi::views
