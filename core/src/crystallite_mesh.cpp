// SPDX-License-Identifier: BSD-3-Clause
#include "edi/crystallite_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace edi {

namespace {

using Vec = std::array<double, 3>;

// The base bodies of crysta's shape model, half-extent 1: a unit sphere, a cylinder of radius 1 and height 2 along z,
// the cube [-1, 1]^3 and a hexagonal prism of circumradius 1 with a corner on x. Each vertex carries its normal.
struct Base {
    std::vector<Vec> points;
    std::vector<Vec> normals;
    std::vector<std::uint32_t> indices;

    std::uint32_t add(const Vec& point, const Vec& normal) {
        points.push_back(point);
        normals.push_back(normal);
        return static_cast<std::uint32_t>(points.size() - 1);
    }
    void triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c) { indices.insert(indices.end(), {a, b, c}); }
    // A flat polygon, its corners counter-clockwise seen from outside.
    void face(const std::vector<Vec>& corners, const Vec& normal) {
        const auto first = static_cast<std::uint32_t>(points.size());
        for (const Vec& corner : corners) add(corner, normal);
        for (std::uint32_t i = 1; i + 1 < corners.size(); ++i) triangle(first, first + i, first + i + 1);
    }
};

constexpr int kSegments = 48;

Base sphere() {
    Base base;
    constexpr int rings = kSegments / 2;
    for (int r = 0; r <= rings; ++r) {
        const double theta = std::numbers::pi * r / rings;
        for (int s = 0; s <= kSegments; ++s) {
            const double phi = 2.0 * std::numbers::pi * s / kSegments;
            const Vec p{std::sin(theta) * std::cos(phi), std::sin(theta) * std::sin(phi), std::cos(theta)};
            base.add(p, p);
        }
    }
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < kSegments; ++s) {
            const auto a = static_cast<std::uint32_t>(r * (kSegments + 1) + s);
            const auto b = a + kSegments + 1;
            base.triangle(a, b, a + 1);
            base.triangle(a + 1, b, b + 1);
        }
    }
    return base;
}

// A prism of `sides` corners (smooth side when `smooth`, for the cylinder) of circumradius 1 and height 2.
Base prism(int sides, bool smooth) {
    Base base;
    std::vector<Vec> ring;
    for (int s = 0; s < sides; ++s) {
        const double phi = 2.0 * std::numbers::pi * s / sides;
        ring.push_back({std::cos(phi), std::sin(phi), 0.0});
    }
    for (int s = 0; s < sides; ++s) {
        const Vec& a = ring[static_cast<std::size_t>(s)];
        const Vec& b = ring[static_cast<std::size_t>((s + 1) % sides)];
        if (smooth) {
            const auto i = base.add({a[0], a[1], -1.0}, a);
            base.add({b[0], b[1], -1.0}, b);
            base.add({b[0], b[1], 1.0}, b);
            base.add({a[0], a[1], 1.0}, a);
            base.triangle(i, i + 1, i + 2);
            base.triangle(i, i + 2, i + 3);
        } else {
            const double length = std::hypot(a[0] + b[0], a[1] + b[1]);
            const Vec normal{(a[0] + b[0]) / length, (a[1] + b[1]) / length, 0.0};
            base.face({{a[0], a[1], -1.0}, {b[0], b[1], -1.0}, {b[0], b[1], 1.0}, {a[0], a[1], 1.0}}, normal);
        }
    }
    std::vector<Vec> top;
    std::vector<Vec> bottom;
    for (int s = 0; s < sides; ++s) {
        const Vec& a = ring[static_cast<std::size_t>(s)];
        top.push_back({a[0], a[1], 1.0});
        const Vec& b = ring[static_cast<std::size_t>((sides - s) % sides)];
        bottom.push_back({b[0], b[1], -1.0});
    }
    base.face(top, {0.0, 0.0, 1.0});
    base.face(bottom, {0.0, 0.0, -1.0});
    return base;
}

Base box() {
    Base base;
    for (int axis = 0; axis < 3; ++axis) {
        for (const double side : {-1.0, 1.0}) {
            const auto u = static_cast<std::size_t>((axis + 1) % 3);
            const auto v = static_cast<std::size_t>((axis + 2) % 3);
            const auto w = static_cast<std::size_t>(axis);
            Vec normal{};
            normal[w] = side;
            std::vector<Vec> corners;
            for (const auto& [x, y] : {std::pair{-1.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}, {-1.0, 1.0}}) {
                Vec corner{};
                corner[w] = side;
                corner[u] = x;
                corner[v] = side > 0.0 ? y : -y;
                corners.push_back(corner);
            }
            base.face(corners, normal);
        }
    }
    return base;
}

}  // namespace

CrystalliteMesh crystallite_mesh(const CrystalliteBody& body) {
    const Base base = body.body == "sphere"            ? sphere()
                      : body.body == "cylinder"        ? prism(kSegments, true)
                      : body.body == "box"             ? box()
                      : body.body == "hexagonal_prism" ? prism(6, false)
                                                       : throw std::invalid_argument("'" + body.body +
                                                                                     "' is not a crystallite body");
    const double longest = *std::max_element(body.lengths.begin(), body.lengths.end());
    if (!(longest > 0.0) || !(*std::min_element(body.lengths.begin(), body.lengths.end()) > 0.0)) {
        throw std::invalid_argument("a crystallite length is not positive");
    }
    // A base point p goes to sum_i (L_i / 2) p_i axis_i, scaled by the longest length; a normal by the inverse
    // transpose, sum_i (n_i / L_i) axis_i, made unit.
    const auto& axes = body.axes;
    const double det = axes[0][0] * (axes[1][1] * axes[2][2] - axes[1][2] * axes[2][1]) -
                       axes[0][1] * (axes[1][0] * axes[2][2] - axes[1][2] * axes[2][0]) +
                       axes[0][2] * (axes[1][0] * axes[2][1] - axes[1][1] * axes[2][0]);
    CrystalliteMesh mesh;
    for (std::size_t v = 0; v < base.points.size(); ++v) {
        Vec point{};
        Vec normal{};
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                point[j] += 0.5 * body.lengths[i] / longest * base.points[v][i] * axes[i][j];
                normal[j] += base.normals[v][i] / body.lengths[i] * axes[i][j];
            }
        }
        const double size = std::hypot(normal[0], normal[1], normal[2]);
        for (std::size_t j = 0; j < 3; ++j) {
            mesh.positions.push_back(static_cast<float>(point[j]));
            mesh.normals.push_back(static_cast<float>(size > 0.0 ? normal[j] / size : 0.0));
        }
    }
    // Left-handed axes mirror the body, which turns its triangles inside out.
    for (std::size_t t = 0; t < base.indices.size(); t += 3) {
        mesh.indices.push_back(base.indices[t]);
        mesh.indices.push_back(base.indices[t + (det < 0.0 ? 2 : 1)]);
        mesh.indices.push_back(base.indices[t + (det < 0.0 ? 1 : 2)]);
    }
    return mesh;
}

}  // namespace edi
