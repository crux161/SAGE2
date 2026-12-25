// SPDX-License-Identifier: MPL-2.0
// Scene file version 3: everything needed to rebuild a scene in an empty engine. Versions 1 and 2
// only move entities that already exist, which is not enough to open a project's start scene.
#pragma once
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_world_abi.h>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sage2::project {
struct SceneEntity {
    std::string name;
    Sage2WorldTransform transform{};
    Sage2AssetGuid mesh{}, material{}; // both zero: nothing to draw
};
struct SceneProperty {
    std::string type, property;
    float value{};
};
struct SceneFile {
    std::optional<Sage2Camera> camera;
    std::vector<SceneEntity> entities;
    std::vector<std::pair<Sage2AssetGuid, Sage2MaterialParams>> materials;
    std::vector<SceneProperty> properties;
    std::vector<std::string> bundles; // SAGE·Lab's Base64 records of imported scenes
};
inline constexpr std::size_t kMaxSceneBytes = 256u * 1024 * 1024;
inline constexpr std::size_t kMaxSceneEntities = 65536;

std::string write_scene(const SceneFile& scene);
// The whole text is checked before anything is returned; the error names the line.
std::expected<SceneFile, std::string> read_scene(std::string_view text);
} // namespace sage2::project
