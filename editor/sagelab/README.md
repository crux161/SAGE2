# SAGE·Lab

MPL-2.0 Qt6 Widgets editor. Uses dynamically linked `Qt6::Core`, `Qt6::Gui`,
`Qt6::Widgets` only; CMake configuration fails if `Qt6::Widgets` is not a
`SHARED_LIBRARY`. No QML or Qt Quick.

The editor includes only the public engine C11 ABI and the C11 graphics
extension, never private C++ engine headers. It adopts the engine instance into
`QVulkanInstance` and uses `surfaceForWindow()` rather than a raw `winId()`.
SQLite persistence/cooking and the real asset database begin in M2.

## Startup

The splash is on by default. Open **Preferences…** from the application menu
on macOS or **Edit** elsewhere. Under **Startup**, clear **Show the splash
screen when SAGE·Lab starts** and click **OK**. This takes effect at the
next launch and leaves workspace layouts alone.

The editor embeds the finished Bloodshot still
[`SAGE-Lab-Splash.png`](../../resources/images/SAGE-Lab-Splash.png).
It needs no external artwork, media player or sound. The version comes
from the SAGE2 build. Device and Vulkan details appear once the graphics
session is available. Percentages mark startup stages, with no timed hold
before the first rendered frame. Self-tests and import reports skip the splash.

## Layout

| File | Role |
| --- | --- |
| `main.cpp` | Main window: engine session, viewport, workspaces, undo, menus |
| `startup.*` | Startup splash and Preferences dialog |
| `panels.*` | Outliner, Inspector, Content Browser, Content Library, Console, Renderer stats, Sculpt shelf/tools |
| `world_panel.*`, `world_map.cpp` | World panel (file, navigation, override brushes, settings) and the partition map with streaming statistics |
| `world_self_test.inl` | Scripted `--m8-self-test` that drives the World workspace through its own widgets |
| `widgets.*` | Tab-headed dock panels, segmented controls, collapsible sections, scrubbable XYZ fields |
| `icons.*` | Lucide font glyphs and QPainter asset previews |
| `theme.*` | Palette, typography and interface scaling |
| `code/`, `lsp/`, `rpc/` | Scintilla code dock, C# language server client and process transport |
| `model.hpp` | Editor-side copies of ABI snapshots |

## Workspaces

- **Layout** — Outliner, Renderer stats, Inspector, Content Browser / Console.
- **Look-Dev** — adds the Content Library (materials, textures, shaders) above the Inspector.
- **Sculpt** — Sculpt Tools, brush shelf and Inspector. Brush/tool state is
  editor-side only until the engine exposes editable mesh data.
- **World** — streamed open world: the World panel on the right, the partition
  map and streaming statistics below the viewport.

Each workspace keeps its own dock arrangement for the session and across runs
(`QSettings`), except in the self-test modes.

Open the Code dock through **File → Open Project Source**. Source editing is
available before trust. A trusted project can build and use the C# language
server. **Edit → Interface Scale** applies at the next launch. [Editor guide](../../docs/LANGUAGE_SERVER.md)

## What is wired to the engine

Entity create/duplicate/delete, transform editing (typing, scrubbing the axis
tab, and viewport arrow-key nudges with the Move/Rotate/Scale tools), mesh and
material assignment, asset snapshots, GPU capture and live renderer
statistics all go through the C11 ABI. Transform, renderable and rename edits
are undoable; entity deletion is not yet. Entity and asset display names are
editor metadata until the M2 asset database.

## Streamed worlds

Opening a `.sage2world` file (or cooking one from a seed, which pauses the
editor) streams it into the viewport through `Sage2WorldApi`. While a world is
open the viewport edits the engine's 64-bit camera: hold the right mouse button
and use W A S D Q E, Shift for speed, the wheel to change it. Closing the world
returns the previous scene camera and renderer.

Overrides (raise, flatten, clear, plant, paint) are layered over the cooked file
and are undoable. They belong to the world file for the rest of the session and
are applied again when it is reopened, but they are not saved to disk yet.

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
