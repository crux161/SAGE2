# SAGE·Lab

MPL-2.0 Qt6 Widgets editor. Uses dynamically linked `Qt6::Core`, `Qt6::Gui`,
`Qt6::Widgets` only; CMake configuration fails if `Qt6::Widgets` is not a
`SHARED_LIBRARY`. No QML or Qt Quick.

The editor includes only the public engine C11 ABI and the C11 graphics
extension, never private C++ engine headers. It adopts the engine instance into
`QVulkanInstance` and uses `surfaceForWindow()` rather than a raw `winId()`.
SQLite persistence/cooking and the real asset database begin in M2.

## Layout

| File | Role |
| --- | --- |
| `main.cpp` | Main window: engine session, viewport, workspaces, undo, menus |
| `panels.*` | Outliner, Inspector, Content Browser, Content Library, Console, Renderer stats, Sculpt shelf/tools |
| `widgets.*` | Tab-headed dock panels, segmented controls, collapsible sections, scrubbable XYZ fields |
| `icons.*` | QPainter-drawn glyphs and asset previews (no image resources or icon-font licences) |
| `theme.*` | Palette and stylesheet: graphite surfaces, one blue accent, semantic axis/asset/log colours |
| `model.hpp` | Editor-side copies of ABI snapshots |

## Workspaces

- **Layout** — Outliner, Renderer stats, Inspector, Content Browser / Console.
- **Look-Dev** — adds the Content Library (materials, textures, shaders) above the Inspector.
- **Sculpt** — Sculpt Tools, brush shelf and Inspector. Brush/tool state is
  editor-side only until the engine exposes editable mesh data.

Each workspace keeps its own dock arrangement for the session and across runs
(`QSettings`), except in `--self-test`.

## What is wired to the engine

Entity create/duplicate/delete, transform editing (typing, scrubbing the axis
tab, and viewport arrow-key nudges with the Move/Rotate/Scale tools), mesh and
material assignment, asset snapshots, GPU capture and live renderer
statistics all go through the C11 ABI. Transform, renderable and rename edits
are undoable; entity deletion is not yet. Entity and asset display names are
editor metadata until the M2 asset database.

All original files in this directory are MPL-2.0 unless otherwise identified.
See [LICENSE](LICENSE) and the [architecture decision](../../docs/decisions/0001-sage2-architecture.md).

## Blender scene assets

**File → Configure Blender Import…** selects the separate Saltimbocca process
manifest and a compatible local Blender installation. **Import Blender Scene**
exports a current-frame static model/material snapshot in a QProcess and
hydrates the hierarchy, scale, per-primitive materials, typed collider/LOD tags
and whitelisted metadata through `Sage2SceneApi`. No Blender/Python runtime is
linked into the editor. Imported scene format v2 retains durable bundle
references and overrides across save/reopen. See [DCC Import](../../docs/DCC_IMPORT.md)
for configuration, version discovery, supported features and qualification.
