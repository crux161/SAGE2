// SPDX-License-Identifier: Apache-2.0
// Reader for the sculpted prop meshes baked by tools/bake_world_props.py (.s2p).
#pragma once
#include "../render/cluster_dag.hpp"
#include <cstddef>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace sage2::world {

enum class PropBlobError : std::uint8_t { Header, Checksum, Record, NotFound, Vertex, Index };

// Every offset, count, index and normal is checked, whether or not the checksum holds.
// Vertices carry uv = (material id, grain axis), both constant over each connected solid.
[[nodiscard]] std::expected<std::vector<render::GpuTriangle>, PropBlobError> decode_prop(std::span<const std::byte> blob, std::string_view name);
// The file compiled into this binary.
[[nodiscard]] std::span<const std::byte> embedded_props() noexcept;
[[nodiscard]] std::uint64_t prop_blob_hash(std::span<const std::byte> body) noexcept; // of everything after the header

inline constexpr std::size_t kPropBlobHeaderBytes = 32, kPropBlobRecordBytes = 64, kPropBlobHashOffset = 16;
inline constexpr std::uint32_t kPropMaterials = 20; // MATERIALS in tools/bake_world_props.py, sculpted_material() in lighting_gbuffer.slang
} // namespace sage2::world
