// SPDX-License-Identifier: Apache-2.0
// Trial step 5: puts a patch of voxel ground into SAGE2's streamed world. Only the private copy of the
// engine that look.py builds calls this.
#pragma once
#include "world/generator.hpp"

namespace dig {
// Replaces part of one terrain tile, as DIG_LOOK says; leaves every other node alone.
void look(const sage2::world::NodeDesc& node, sage2::world::NodeData& data);
}
