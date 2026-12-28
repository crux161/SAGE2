// SPDX-License-Identifier: Apache-2.0
// M9 cloth: what hangs on the buildings, gates and shrines of the streamed world, and where. Positions were measured on the
// baked models; tests/hangings_test.cpp holds them against those.
#pragma once
#include "cloth.hpp"
#include "../world/generator.hpp"
#include <vector>

namespace sage2::render {

inline constexpr double kHangReach = 320.0; // m from the eye, for the largest; a cloth is shown up to 120 times its own size
[[nodiscard]] bool bears_cloth(std::uint32_t mesh) noexcept;
// Adds what hangs on one prop. `origin` is that of its node.
void hang_cloth(const world::PropInstance& p, const world::WorldPos& origin, std::vector<ClothItem>& out);

} // namespace sage2::render
