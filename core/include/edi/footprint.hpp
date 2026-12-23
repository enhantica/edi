// SPDX-License-Identifier: BSD-3-Clause
// What an edit may change (edi ADR-0149). Every `Edit` names it, and Undo keeps those parts of the project from
// before the edit. It is an upper bound: what the edit left as it was is dropped once the edit ran.
#pragma once

#include <cstdint>
#include <initializer_list>
#include <vector>

namespace edi {

struct Structure;
struct ExperimentBase;

// The parts a project is kept in. A new saved category joins one of them or gets its own, in history.cpp.
enum class Section : std::uint8_t {
    // The project's own.
    Order,  // which structures and experiments there are, and their order
    Metadata,
    Settings,  // the fitting mode, the minimizer, the s.u. rule
    StructureView,
    Report,
    ReportFiles,
    Charts,
    Scan,
    Relations,  // aliases, constraints, shared parameters and the points' own starts
    Sets,
    FitRecord,
    // A structure's.
    StructureName,
    StructureSettings,
    Cell,
    Sites,
    Magnetic,
    // An experiment's.
    ExperimentName,
    ExperimentSettings,
    Peak,
    Instrument,
    Links,  // the linked structures with their texture, size and strain
    Absorption,
    Extinction,
    Background,
    Exclusions,
    Reflections,  // how they are merged and counted, and the special ones
    DataSource,
    FitShare,
    Data,
    Count
};

class Sections {
   public:
    constexpr Sections() = default;
    constexpr Sections(std::initializer_list<Section> sections) {
        for (const Section section : sections) bits_ |= bit(section);
    }
    static constexpr Sections range(Section first, Section last) {
        Sections out;
        for (auto at = static_cast<unsigned>(first); at <= static_cast<unsigned>(last); ++at) out.bits_ |= 1U << at;
        return out;
    }
    constexpr bool has(Section section) const { return (bits_ & bit(section)) != 0; }
    constexpr bool empty() const { return bits_ == 0; }
    friend constexpr bool operator==(Sections, Sections) = default;
    friend constexpr Sections operator|(Sections a, Sections b) {
        a.bits_ |= b.bits_;
        return a;
    }
    friend constexpr Sections operator&(Sections a, Sections b) {
        a.bits_ &= b.bits_;
        return a;
    }

   private:
    static constexpr std::uint32_t bit(Section section) { return 1U << static_cast<unsigned>(section); }
    static_assert(static_cast<unsigned>(Section::Count) <= 32);
    std::uint32_t bits_ = 0;
};

inline constexpr Sections kProjectSections = Sections::range(Section::Order, Section::FitRecord);
inline constexpr Sections kStructureSections = Sections::range(Section::StructureName, Section::Magnetic);
// The measured data is apart: only an edit that brings or removes some names it.
inline constexpr Sections kExperimentSections = Sections::range(Section::ExperimentName, Section::FitShare);
inline constexpr Sections kAnyExperimentSection = kExperimentSections | Sections{Section::Data};
// Every part that holds a parameter.
inline constexpr Sections kParameterSections{Section::Cell,       Section::Sites,      Section::Magnetic,
                                             Section::Peak,       Section::Instrument, Section::Links,
                                             Section::Absorption, Section::Extinction, Section::Background,
                                             Section::Reflections, Section::FitShare};

// What names a parameter by its path: the relations, the extraction rules and the fit record.
inline constexpr Sections kNamingSections{Section::Relations, Section::Scan, Section::FitRecord};

class Footprint {
   public:
    // Nothing a step keeps: a view, or a change another step already holds.
    static Footprint none() { return {}; }
    // The project's own parts.
    static Footprint project(Sections sections) { return every(sections & kProjectSections); }
    // These parts of the project, of every structure and of every experiment.
    static Footprint every(Sections sections) {
        Footprint out;
        out.everywhere_ = sections;
        return out;
    }
    // Parameters anywhere: one value can set others through the relations.
    static Footprint parameters() { return every(kParameterSections); }
    static Footprint relations() { return every(kParameterSections | Sections{Section::Relations}).rebinding(); }
    static Footprint document() { return every(kProjectSections | kStructureSections | kExperimentSections); }
    // The document with its measured data.
    static Footprint loaded() {
        return every(kProjectSections | kStructureSections | kExperimentSections | Sections{Section::Data}).rebinding();
    }
    // What names a parameter by the ids of its rows comes along, as it follows an id that changes.
    static Footprint structure(const Structure& structure, Sections sections = kStructureSections) {
        Footprint out;
        out.everywhere_ = kNamingSections;
        out.structures_.push_back({&structure, sections & kStructureSections});
        return out;
    }
    static Footprint experiment(const ExperimentBase& experiment, Sections sections = kExperimentSections) {
        Footprint out;
        out.everywhere_ = kNamingSections;
        out.experiments_.push_back({&experiment, sections & kAnyExperimentSection});
        return out;
    }

    // The same parts, by an edit that adds, removes or changes an alias or a constraint, renames what they name, or
    // copies a row with its Free flags. A fit shown step by step finds what it wrote by these, so they wait for its end.
    Footprint rebinding() const {
        Footprint out = *this;
        out.rebinds_ = true;
        return out;
    }
    bool rebinds() const { return rebinds_; }

    friend Footprint operator|(Footprint a, const Footprint& b) {
        a.rebinds_ = a.rebinds_ || b.rebinds_;
        a.everywhere_ = a.everywhere_ | b.everywhere_;
        a.structures_.insert(a.structures_.end(), b.structures_.begin(), b.structures_.end());
        a.experiments_.insert(a.experiments_.end(), b.experiments_.begin(), b.experiments_.end());
        return a;
    }

    bool empty() const { return everywhere_.empty() && structures_.empty() && experiments_.empty(); }
    // The parts it names of the project and of every structure and experiment.
    Sections everywhere() const { return everywhere_; }
    Sections of_project() const { return everywhere_ & kProjectSections; }
    Sections of(const Structure& structure) const { return named(structures_, &structure, kStructureSections); }
    Sections of(const ExperimentBase& experiment) const {
        return named(experiments_, &experiment, kAnyExperimentSection);
    }

   private:
    template <typename T>
    struct Named {
        const T* owner = nullptr;
        Sections sections;
    };
    template <typename T>
    Sections named(const std::vector<Named<T>>& rows, const T* owner, Sections all) const {
        Sections out = everywhere_ & all;
        for (const Named<T>& row : rows) {
            if (row.owner == owner) out = out | row.sections;
        }
        return out;
    }

    bool rebinds_ = false;
    Sections everywhere_;
    std::vector<Named<Structure>> structures_;
    std::vector<Named<ExperimentBase>> experiments_;
};

}  // namespace edi
