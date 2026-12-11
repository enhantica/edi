// SPDX-License-Identifier: BSD-3-Clause
#pragma once
// The magnetic analysis and the k search as QML reads them, typed (ADR-0015 §2): a preset k, a
// site of the parent, a candidate peak, the k search's state and its snapshot, a ranked
// propagation vector, and the found magnetic groups. Each keeps the field names the dialogs and
// the chart already used.
#include <QtQml/qqmlregistration.h>

#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QStringList>

namespace edi_app {

// A special k of the parent's space group with its label and, from the engine, its magnetic cell;
// the magnetic popup's k box lists them, Γ first.
struct MagneticPreset {
    Q_GADGET
    QML_VALUE_TYPE(magneticPreset)
    Q_PROPERTY(QString k MEMBER k CONSTANT)
    Q_PROPERTY(QString label MEMBER label CONSTANT)
    Q_PROPERTY(QString cell MEMBER cell CONSTANT)

   public:
    QString k, label, cell;
    bool operator==(const MagneticPreset&) const = default;
};

// A site of the parent structure, by id and type symbol, and whether the popup ticks it as
// magnetic at first.
struct MagneticSite {
    Q_GADGET
    QML_VALUE_TYPE(magneticSite)
    Q_PROPERTY(QString id MEMBER id CONSTANT)
    Q_PROPERTY(QString type MEMBER type CONSTANT)
    Q_PROPERTY(bool magnetic MEMBER magnetic CONSTANT)

   public:
    QString id, type;
    bool magnetic = false;
    bool operator==(const MagneticSite&) const = default;
};

// An experiment linking the parent, and whether Find k from data may run on it; `reason` says why
// not.
struct MagneticDataChoice {
    Q_GADGET
    QML_VALUE_TYPE(magneticDataChoice)
    Q_PROPERTY(int index MEMBER index CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(bool eligible MEMBER eligible CONSTANT)
    Q_PROPERTY(QString reason MEMBER reason CONSTANT)

   public:
    int index = -1;
    QString name;
    bool eligible = false;
    QString reason;
    bool operator==(const MagneticDataChoice&) const = default;
};

// A peak of the pattern the k search may mark: its position on the pattern's axis and in d, its
// tolerance and half width, how far it stands above the fit, whether it lies on an allowed
// reflection and whether marking suggested it.
struct MagneticPeak {
    Q_GADGET
    QML_VALUE_TYPE(magneticPeak)
    Q_PROPERTY(double x MEMBER x CONSTANT)
    Q_PROPERTY(double d MEMBER d CONSTANT)
    Q_PROPERTY(double tolerance MEMBER tolerance CONSTANT)
    Q_PROPERTY(double significance MEMBER significance CONSTANT)
    Q_PROPERTY(double halfWidth MEMBER halfWidth CONSTANT)
    Q_PROPERTY(bool onAllowed MEMBER onAllowed CONSTANT)
    Q_PROPERTY(bool suggested MEMBER suggested CONSTANT)

   public:
    double x = 0, d = 0, tolerance = 0, significance = 0, halfWidth = 0;
    bool onAllowed = false, suggested = false;
    bool operator==(const MagneticPeak&) const = default;
};

// The k search of the current experiment: whether marking is on and its session, the experiment
// and its admitted parent, the note shown while marking, the candidate peaks, the marks as indices
// into them, and, after a search on exactly these marks, each mark's role in the chosen row's
// indexing (empty until then).
struct KSearchState {
    Q_GADGET
    QML_VALUE_TYPE(kSearchState)
    Q_PROPERTY(bool active MEMBER active CONSTANT)
    Q_PROPERTY(int session MEMBER session CONSTANT)
    Q_PROPERTY(int experiment MEMBER experiment CONSTANT)
    Q_PROPERTY(int parent MEMBER parent CONSTANT)
    Q_PROPERTY(QString note MEMBER note CONSTANT)
    Q_PROPERTY(QList<edi_app::MagneticPeak> candidates MEMBER candidates CONSTANT)
    Q_PROPERTY(QList<int> marks MEMBER marks CONSTANT)
    Q_PROPERTY(QStringList roles MEMBER roles CONSTANT)

   public:
    bool active = false;
    int session = 0;
    int experiment = -1;
    int parent = -1;
    QString note;
    QList<MagneticPeak> candidates;
    QList<int> marks;
    QStringList roles;
    bool operator==(const KSearchState&) const = default;
};

// Find k's snapshot as the dialogs hold it: its identity, the parent and experiment by row, and
// the marked peaks. An id of 0 is the refusal (nothing marked, or the parent no longer the
// experiment's one crystal).
struct KSearchSnapshotHandle {
    Q_GADGET
    QML_VALUE_TYPE(kSearchSnapshotHandle)
    Q_PROPERTY(qint64 id MEMBER id CONSTANT)
    Q_PROPERTY(int parent MEMBER parent CONSTANT)
    Q_PROPERTY(int experiment MEMBER experiment CONSTANT)
    Q_PROPERTY(QList<edi_app::MagneticPeak> marks MEMBER marks CONSTANT)

   public:
    qint64 id = 0;
    int parent = -1;
    int experiment = -1;
    QList<MagneticPeak> marks;
    bool operator==(const KSearchSnapshotHandle&) const = default;
};

// One ranked propagation vector: its rank in the search, the k and its special-point label, the
// engine's stage (1 for a special point), how many marked peaks it indexes, the worst misfit,
// whether another k does as well, the verdict, the magnetic cell's size in parent cells, the
// undetermined components with the engine's estimate, and each mark's role.
struct KVectorRow {
    Q_GADGET
    QML_VALUE_TYPE(kVectorRow)
    Q_PROPERTY(int rank MEMBER rank CONSTANT)
    Q_PROPERTY(QString k MEMBER k CONSTANT)
    Q_PROPERTY(QString label MEMBER label CONSTANT)
    Q_PROPERTY(int stage MEMBER stage CONSTANT)
    Q_PROPERTY(int explained MEMBER explained CONSTANT)
    Q_PROPERTY(double misfit MEMBER misfit CONSTANT)
    Q_PROPERTY(bool equallyGood MEMBER equallyGood CONSTANT)
    Q_PROPERTY(QString verdict MEMBER verdict CONSTANT)
    Q_PROPERTY(int parentCells MEMBER parentCells CONSTANT)
    Q_PROPERTY(int undetermined MEMBER undetermined CONSTANT)
    Q_PROPERTY(QString estimate MEMBER estimate CONSTANT)
    Q_PROPERTY(QStringList roles MEMBER roles CONSTANT)
    // A multi row's arms of k's star, k first; empty for a single k.
    Q_PROPERTY(QStringList members MEMBER members CONSTANT)

   public:
    int rank = 0;
    QString k, label;
    int stage = 0;
    int explained = 0;
    double misfit = 0;
    bool equallyGood = false;
    QString verdict;
    int parentCells = 1;
    int undetermined = 0;
    QString estimate;
    QStringList roles;
    QStringList members;
    bool operator==(const KVectorRow&) const = default;
};

// A magnetic group by its BNS symbol, name and type (1 to 4): the parent of a found graph.
struct MagneticGroupRef {
    Q_GADGET
    QML_VALUE_TYPE(magneticGroupRef)
    Q_PROPERTY(QString bns MEMBER bns CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(int type MEMBER type CONSTANT)

   public:
    QString bns, name;
    int type = 0;
    bool operator==(const MagneticGroupRef&) const = default;
};

// One found magnetic group: its identity, type, level in the graph (1 maximal), embedding, domain
// count, whether it has a net moment and whether the chosen sites may carry one, the transform to
// the BNS standard, each site's allowed moment components, and the nodes below it.
struct MagneticNode {
    Q_GADGET
    QML_VALUE_TYPE(magneticNode)
    Q_PROPERTY(QString bns MEMBER bns CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(int type MEMBER type CONSTANT)
    Q_PROPERTY(int row MEMBER row CONSTANT)
    Q_PROPERTY(int embedding MEMBER embedding CONSTANT)
    Q_PROPERTY(int domains MEMBER domains CONSTANT)
    Q_PROPERTY(bool netMoment MEMBER netMoment CONSTANT)
    Q_PROPERTY(bool momentAllowed MEMBER momentAllowed CONSTANT)
    Q_PROPERTY(QString transform MEMBER transform CONSTANT)
    Q_PROPERTY(QString moments MEMBER moments CONSTANT)
    Q_PROPERTY(QList<int> subgroups MEMBER subgroups CONSTANT)
    // The irreps whose isotropy subgroup the group is, each with its order-parameter direction, and, for a group
    // that is none's, the irreps its moments need (crysta's MagneticCandidateNode).
    Q_PROPERTY(QStringList isotropy MEMBER isotropy CONSTANT)
    Q_PROPERTY(QStringList needs MEMBER needs CONSTANT)

   public:
    QString bns, name;
    int type = 0;
    int row = 0;
    int embedding = 1;
    int domains = 1;
    bool netMoment = false;
    bool momentAllowed = false;
    QString transform, moments;
    QList<int> subgroups;
    QStringList isotropy, needs;
    bool operator==(const MagneticNode&) const = default;
};

// The groups a search found: the request it answers, the Find k snapshot and row it was opened for
// (0 and -1 from the Structure page), the magnetic cell, the parent group and the nodes.
struct MagneticGraph {
    Q_GADGET
    QML_VALUE_TYPE(magneticGraph)
    Q_PROPERTY(int graphId MEMBER graphId CONSTANT)
    Q_PROPERTY(qint64 snapshot MEMBER snapshot CONSTANT)
    Q_PROPERTY(int row MEMBER row CONSTANT)
    // The propagation vectors searched, in the toolbar's order.
    Q_PROPERTY(QStringList members MEMBER members CONSTANT)
    Q_PROPERTY(QString cell MEMBER cell CONSTANT)
    Q_PROPERTY(int parentCells MEMBER parentCells CONSTANT)
    Q_PROPERTY(edi_app::MagneticGroupRef parent MEMBER parent CONSTANT)
    Q_PROPERTY(QList<edi_app::MagneticNode> nodes MEMBER nodes CONSTANT)
    // crysta's reason when the irreps were not computed; empty when they were.
    Q_PROPERTY(bool irrepsFound MEMBER irrepsFound CONSTANT)
    Q_PROPERTY(QString isotropyRefusal MEMBER isotropyRefusal CONSTANT)
    // The k point's letter (`GM`) and the largest real dimension of its irreps (edi's MagneticCandidateGraph).
    Q_PROPERTY(QString irrepPoint MEMBER irrepPoint CONSTANT)
    Q_PROPERTY(int irrepDimension MEMBER irrepDimension CONSTANT)

   public:
    int graphId = 0;
    qint64 snapshot = 0;
    int row = -1;
    QStringList members;
    QString cell;
    int parentCells = 1;
    MagneticGroupRef parent;
    QList<MagneticNode> nodes;
    bool irrepsFound = false;
    QString isotropyRefusal;
    QString irrepPoint;
    int irrepDimension = 0;
    bool operator==(const MagneticGraph&) const = default;
};

}  // namespace edi_app
