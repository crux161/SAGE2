// SPDX-License-Identifier: MPL-2.0
// Resolution-independent editor glyphs painted with QPainter, so SAGE·Lab ships
// a coherent icon set without image resources or third-party icon licences.
#pragma once
#include <QColor>
#include <QIcon>
#include <QPixmap>

namespace lab {
enum class Glyph {
    Scene, Entity, Mesh, Material, Texture, Shader, Search, Plus, Duplicate, Trash,
    Refresh, Capture, Select, Move, Rotate, Scale, Brush, Grid, List, Undo, Redo,
    Reset, Copy, Clear, Info, Warning, Error, Layout, LookDev, Sculpt, Gpu, Float,
    Close, Check, Symmetry, Stats, Frame, Folder, Link, More,
    World, Raise, Flatten, ClearFoliage, AddFoliage, PaintBiome, Focus
};

// Themed icon: dim at rest, white when active/checked, faint when disabled.
QIcon icon(Glyph glyph);
// Icon painted in a single colour for every mode/state.
QIcon icon(Glyph glyph, const QColor& color);
QPixmap pixmap(Glyph glyph, const QColor& color, int size, qreal dpr);

// Asset preview tiles for the content browser and material library.
enum class Preview { Mesh, Texture, Material, Shader };
QPixmap preview(Preview kind, quint64 seed, int size, qreal dpr);
} // namespace lab
