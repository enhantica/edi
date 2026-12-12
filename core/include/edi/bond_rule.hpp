// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_BOND_RULE_HPP
#define EDI_BOND_RULE_HPP

#include <string>
#include <utility>

namespace edi {

/// An element pair, its two symbols in text order, so `Fe O` and `O Fe` are one pair (crysta
/// ADR-0074 addendum).
using ElementPair = std::pair<std::string, std::string>;
/// One element pair's bond range: the pair bonds when enabled and min_distance <= d <= max_distance,
/// in place of the automatic rule (crysta's `_geom_bond_rule` row).
struct BondRule {
    double min_distance = 0.0;
    double max_distance = 0.0;
    bool enabled = true;
    friend bool operator==(const BondRule&, const BondRule&) = default;
};

/// One element pair of a structure as the Bond settings table shows it: the automatic range, the
/// rule in use (the declared one, else the automatic range, enabled) and whether a rule is declared.
struct BondPairRow {
    ElementPair pair;
    double automatic_min = 0.0;
    double automatic_max = 0.0;
    BondRule rule;
    bool overridden = false;
};

}  // namespace edi

#endif  // EDI_BOND_RULE_HPP
