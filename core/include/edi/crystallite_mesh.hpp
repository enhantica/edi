// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_CRYSTALLITE_MESH_HPP
#define EDI_CRYSTALLITE_MESH_HPP

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace edi {

struct Structure;
struct SampleBroadening;

// A crystallite shape as crysta places it (crysta ADR-0144): the base body ("sphere", "cylinder", "box" or
// "hexagonal_prism"), its axes (rows, unit) and full lengths along them in Å, and the cell axes a, b, c (rows, Å),
// all in the Cartesian frame x along a, z along c*.
struct CrystalliteBody {
    std::string body;
    std::array<std::array<double, 3>, 3> axes{};
    std::array<double, 3> lengths{};
    std::array<std::array<double, 3>, 3> direct{};
};

// The body as triangles for the 3-D picture, scaled so its longest length is 1: flat faces on the box and the
// prism, smooth ones on the sphere and the cylinder's side. Three floats per position and normal, three indices per
// triangle, counter-clockwise seen from outside.
struct CrystalliteMesh {
    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<std::uint32_t> indices;
};

CrystalliteMesh crystallite_mesh(const CrystalliteBody& body);

// The shape of `row`'s crystallite shape model in `structure`, from crysta (crystallite_body). Throws
// std::invalid_argument where crysta cannot place it (an unknown shape, a cylinder in a cubic class).
CrystalliteBody crystallite_body(const Structure& structure, const SampleBroadening& row);

}  // namespace edi

#endif  // EDI_CRYSTALLITE_MESH_HPP
