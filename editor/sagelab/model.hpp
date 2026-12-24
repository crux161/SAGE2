// SPDX-License-Identifier: MPL-2.0
// Editor-side views of engine state. Everything here is copied out of the C11
// ABI snapshots; the editor never includes private C++ engine headers.
#pragma once
#include "icons.hpp"
#include "theme.hpp"
#include <sage2/sage2_graphics_abi.h>
#include <sage2/sage2_lookdev_abi.h>
#include <sage2/sage2_world_abi.h>
#include <QString>
#include <QJsonObject>
#include <array>

namespace lab {
// Positions stay 64-bit from the engine to the undo stack and back.
using Pose = Sage2WorldTransform;

struct EntityView {
    Sage2Entity id{};
    QString name;
    Pose transform{};
    bool hasRenderable{};
    Sage2Renderable renderable{};
    Sage2Entity parent{SAGE2_INVALID_ENTITY};
    QJsonObject metadata;
};

struct AssetView {
    Sage2AssetInfo info{};
    QString name;
    int users{};
};

inline QString typeName(Sage2AssetType type) {
    switch (type) {
    case SAGE2_ASSET_MESH: return "Mesh";
    case SAGE2_ASSET_TEXTURE: return "Texture";
    case SAGE2_ASSET_MATERIAL: return "Material";
    case SAGE2_ASSET_SHADER: return "Shader";
    default: return "Unknown";
    }
}
inline QColor typeColor(Sage2AssetType type) {
    switch (type) {
    case SAGE2_ASSET_MESH: return theme::mesh;
    case SAGE2_ASSET_TEXTURE: return theme::texture;
    case SAGE2_ASSET_MATERIAL: return theme::material;
    case SAGE2_ASSET_SHADER: return theme::shader;
    default: return theme::textDim;
    }
}
inline Glyph typeGlyph(Sage2AssetType type) {
    switch (type) {
    case SAGE2_ASSET_MESH: return Glyph::Mesh;
    case SAGE2_ASSET_TEXTURE: return Glyph::Texture;
    case SAGE2_ASSET_MATERIAL: return Glyph::Material;
    default: return Glyph::Shader;
    }
}
inline Preview typePreview(Sage2AssetType type) {
    switch (type) {
    case SAGE2_ASSET_MESH: return Preview::Mesh;
    case SAGE2_ASSET_TEXTURE: return Preview::Texture;
    case SAGE2_ASSET_MATERIAL: return Preview::Material;
    default: return Preview::Shader;
    }
}
inline QString hex(quint64 v) { return QString("0x%1").arg(v, 16, 16, QChar('0')).toUpper().replace("0X", "0x"); }
inline QString bytes(quint64 v) {
    if (v < 1024) return QString("%1 B").arg(v);
    if (v < 1024 * 1024) return QString("%1 KB").arg(v / 1024.0, 0, 'f', 1);
    return QString("%1 MB").arg(v / (1024.0 * 1024.0), 0, 'f', 1);
}

// Euler XYZ (degrees) <-> quaternion, for human-friendly rotation editing.
std::array<double, 3> toEuler(const Sage2Quat& q);
Sage2Quat fromEuler(const std::array<double, 3>& degrees);
} // namespace lab
