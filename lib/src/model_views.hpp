// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/model.hpp"

// The Python-surface family hierarchies, mirroring crysta's pattern: a concrete class per
// implemented variant, factory-selected from the model's own type tags (factory-on-load), each a
// typed lens over the value-model storage the core (io/adapter/report) keeps using unchanged.
// Bindings-only: nothing in edi's C++ package surface moves. Adding a variant is ADDING A CLASS AND
// REGISTERING IT (model_views_registry.hpp is the registration surface).

namespace edi::views {

struct ExperimentTypeNode {
    ExperimentBase* experiment = nullptr;
    ExperimentType detached;

    ExperimentType& storage() { return experiment ? experiment->experiment_type : detached; }
    const ExperimentType& storage() const { return experiment ? experiment->experiment_type : detached; }
};

// ---- Powder profile --------------------------------------------------------------------------

struct PeakProfileNode {
    edi::ExperimentBase* experiment;
    edi::PeakBase& storage() const {
        edi::canonicalize_peak_specs(experiment->peak);
        return experiment->peak;
    }
    std::vector<edi::Parameter*> parameters() const {
        edi::PeakBase& peak = storage();
        std::vector<edi::Parameter*> values;
        if (peak.mixing_eta_0) values.push_back(&*peak.mixing_eta_0);
        if (peak.mixing_eta_1) values.push_back(&*peak.mixing_eta_1);
        return values;
    }
};

// The abstract peak node (bound as "PeakBase"; the value struct edi::PeakBase stays the storage).
struct PeakNode {
    edi::ExperimentBase* experiment;
    explicit PeakNode(edi::ExperimentBase* experiment) : experiment(experiment) {}
    virtual ~PeakNode() = default;
    // The profile this class presents, or null for one that presents any (the abstract node, a
    // registered extension).
    virtual const char* profile() const { return nullptr; }
    // The peak's fields, through a view of the experiment's current profile only: a view held
    // across a profile switch, or a class built over an experiment of another profile, would
    // otherwise read or write slots the profile does not carry.
    edi::PeakBase& storage() const {
        const char* own = profile();
        const std::string current = edi::effective_peak_type(*experiment);
        if (own != nullptr && current != own) {
            throw std::invalid_argument("this view presents peak type '" + std::string(own) +
                                        "', but the experiment's peak type is '" + current +
                                        "'; read experiment.instrument_profile again");
        }
        edi::canonicalize_peak_specs(experiment->peak);  // every handle carries its slot's metadata
        return experiment->peak;
    }
    std::vector<edi::Parameter*> parameters() const {
        edi::PeakBase& peak = storage();
        auto values = peak.parameters();
        std::erase_if(values, [&peak](const edi::Parameter* value) {
            return (peak.mixing_eta_0 && value == &*peak.mixing_eta_0) ||
                   (peak.mixing_eta_1 && value == &*peak.mixing_eta_1);
        });
        return values;
    }
};

class PeakFactory {
   public:
    struct Row {
        std::function<std::unique_ptr<PeakNode>(edi::ExperimentBase*)> make;
    };
    static bool register_type(const std::string& token, Row row) {
        const bool inserted = table().emplace(token, std::move(row)).second;
        if (!inserted) {
            throw std::logic_error("duplicate peak-profile registration");
        }
        return true;
    }
    // The concrete peak over `experiment`, selected by its stored profile type (an absent tag is
    // the historical TOF-Jorgensen path, exactly the loader's rule). Fails closed on a profile
    // no class registered.
    static std::unique_ptr<PeakNode> make(edi::ExperimentBase* experiment) {
        const std::string type = edi::effective_peak_type(*experiment);
        const auto& all = table();
        const auto found = all.find(type);
        if (found == all.end() || !found->second.make) {
            throw std::invalid_argument("this peak profile has no registered class");
        }
        return found->second.make(experiment);
    }

   private:
    static std::map<std::string, Row>& table() {
        static std::map<std::string, Row> rows;
        return rows;
    }
};

// ---- Instrument ------------------------------------------------------------------------------

struct InstrumentNode {
    edi::ExperimentBase* experiment;
    explicit InstrumentNode(edi::ExperimentBase* experiment) : experiment(experiment) {}
    virtual ~InstrumentNode() = default;
    edi::InstrumentBase& storage() const { return experiment->instrument; }
    std::vector<edi::Parameter*> parameters() const { return storage().parameters(); }
};

// Keyed by (beam mode, radiation probe): the CW family has a neutron and an X-ray instrument,
// and an experiment without a declared probe is neutron (effective_radiation_probe).
class InstrumentFactory {
   public:
    struct Row {
        std::function<std::unique_ptr<InstrumentNode>(edi::ExperimentBase*)> make;
    };
    using Key = std::pair<edi::BeamModeEnum, edi::RadiationProbeEnum>;
    static bool register_type(edi::BeamModeEnum mode, edi::RadiationProbeEnum probe, Row row) {
        const bool inserted = table().emplace(Key{mode, probe}, std::move(row)).second;
        if (!inserted) {
            throw std::logic_error("duplicate instrument registration");
        }
        return true;
    }
    static bool register_type(edi::BeamModeEnum mode, Row row) {
        return register_type(mode, edi::RadiationProbeEnum::NEUTRON, std::move(row));
    }
    static std::unique_ptr<InstrumentNode> make(edi::ExperimentBase* experiment) {
        const auto& all = table();
        const auto found = all.find(Key{experiment->effective_beam_mode(),
                                        experiment->experiment_type.effective_radiation_probe()});
        if (found == all.end() || !found->second.make) {
            throw std::invalid_argument(
                "this beam mode and radiation probe have no registered instrument class");
        }
        return found->second.make(experiment);
    }

   private:
    static std::map<Key, Row>& table() {
        static std::map<Key, Row> rows;
        return rows;
    }
};

// ---- Absorption ------------------------------------------------------------------------------

struct AbsorptionNode {
    edi::ExperimentBase* experiment;
    explicit AbsorptionNode(edi::ExperimentBase* experiment) : experiment(experiment) {}
    virtual ~AbsorptionNode() = default;
    edi::AbsorptionBase& storage() const { return experiment->absorption; }
    std::vector<edi::Parameter*> parameters() const { return storage().parameters(); }
};

// The surface roughness of an experiment, one class per declared model with that model's two parameters.
struct SurfaceRoughnessNode {
    edi::ExperimentBase* experiment;
    SurfaceRoughnessNode(edi::ExperimentBase* experiment, const char* model) : experiment(experiment) {
        const std::string type = storage().type.value_or("none");
        if (type != model) {
            throw std::invalid_argument("experiment '" + experiment->name.value() + "' declares surface roughness type '" +
                                        type + "', not '" + model + "'");
        }
    }
    virtual ~SurfaceRoughnessNode() = default;
    edi::SurfaceRoughnessBase& storage() const { return experiment->surface_roughness; }
    std::vector<edi::Parameter*> parameters() const { return storage().parameters(); }
};
struct NoSurfaceRoughness final : SurfaceRoughnessNode {
    explicit NoSurfaceRoughness(edi::ExperimentBase* experiment) : SurfaceRoughnessNode(experiment, "none") {}
};
struct SuorttiSurfaceRoughness final : SurfaceRoughnessNode {
    explicit SuorttiSurfaceRoughness(edi::ExperimentBase* experiment) : SurfaceRoughnessNode(experiment, "suortti") {}
};
struct PitschkeSurfaceRoughness final : SurfaceRoughnessNode {
    explicit PitschkeSurfaceRoughness(edi::ExperimentBase* experiment) : SurfaceRoughnessNode(experiment, "pitschke") {}
};

// A single crystal's reflections (diffraction-lib CwlReflnData / TofReflnData): the measured
// columns of its `_refln` loop, beside the d, sin(theta)/lambda and F2calc its calculation
// published, recalculated on a read when they are not current, as the powder reflections are.
// A single crystal's calculation range: its resolution limit.
struct ScDataRangeNode {
    edi::ExperimentBase* experiment;
};
// A powder's calculation range (diffraction-lib CwlPdDataRange / TofPdDataRange): the grid of an
// experiment without measured data, else the measured pattern's own range, read-only.
struct PdDataRangeNode {
    edi::ExperimentBase* experiment;
};
struct CwlPdDataRangeNode : PdDataRangeNode {};
struct TofPdDataRangeNode : PdDataRangeNode {};
struct ScReflnView {
    edi::ExperimentBase* experiment;
    explicit ScReflnView(edi::ExperimentBase* experiment) : experiment(experiment) {}
    const edi::ReflnDataBase& measured() const { return rows(); }
    const edi::ReflnDataBase& calculated() const {
        experiment->ensure_computed();
        return rows();
    }
    const edi::ReflnDataBase& rows() const {
        if (!experiment->reflections.has_value()) {
            throw std::logic_error("experiment '" + experiment->name + "' holds no reflections");
        }
        return *experiment->reflections;
    }
};
struct ScCwlReflnView : ScReflnView {
    using ScReflnView::ScReflnView;
};
struct ScTofReflnView : ScReflnView {
    using ScReflnView::ScReflnView;
};

// A single crystal's isotropic Becker-Coppens extinction: its type, mosaic distribution, domain
// radius and mosaic spread.
struct ExtinctionNode {
    edi::ExperimentBase* experiment;
    explicit ExtinctionNode(edi::ExperimentBase* experiment) : experiment(experiment) {}
    edi::ExtinctionBase& storage() const { return experiment->extinction; }
};

class AbsorptionFactory {
   public:
    struct Row {
        std::function<std::unique_ptr<AbsorptionNode>(edi::ExperimentBase*)> make;
    };
    static bool register_type(const std::string& token, Row row) {
        const bool inserted = table().emplace(token, std::move(row)).second;
        if (!inserted) {
            throw std::logic_error("duplicate absorption-type registration: " + token);
        }
        return true;
    }
    // Token resolution mirrors the writer's own rule (io.cpp): an engaged `_absorption.type`
    // names the correction; otherwise an engaged ABSCOR1 is the cylinder correction and a
    // bare block is none. An engaged token no class registered fails closed, naming it.
    static std::unique_ptr<AbsorptionNode> make(edi::ExperimentBase* experiment) {
        const edi::AbsorptionBase& a = experiment->absorption;
        // An untyped block with an engaged mu_r body classifies as the Hewat cylinder, the CW
        // mirror of the ABSCOR1 rule (canonical states always carry the type; this is the
        // hand-built-model fallback only).
        const std::string token =
            a.type ? *a.type
                   : (a.abscor1 ? std::string("cylinder")
                      : a.mu_r                 ? std::string("cylinder-hewat")
                                               : std::string("none"));
        const auto& all = table();
        const auto found = all.find(token);
        if (found == all.end() || !found->second.make) {
            throw std::invalid_argument("absorption type '" + token +
                                        "' has no registered class");
        }
        return found->second.make(experiment);
    }

   private:
    static std::map<std::string, Row>& table() {
        static std::map<std::string, Row> rows;
        return rows;
    }
};

}  // namespace edi::views

