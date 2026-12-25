# SAGE·Lab Project Creation, VCS/Radicle, Tubular/Oski, Scintilla & Dual-Sidecar DAP Proposal

**Status:** Architectural proposal & phased implementation plan (no engine or editor code modified).  
**SAGE2 baseline:** commit `68e3353` (M0–M8 complete on macOS arm64, M9 Field Bus complete, M10–M11 planned; [ROADMAP.md](ROADMAP.md), [ADR 0001](decisions/0001-sage2-architecture.md), [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md), [DCC_IMPORT.md](DCC_IMPORT.md), [CSHARP_LSP_AND_TEMPLATES_ROADMAP.md](CSHARP_LSP_AND_TEMPLATES_ROADMAP.md)).

---

## 1. Executive Summary

This proposal defines the next-generation workbench architecture for **SAGE·Lab** (Qt6 Widgets, MPL-2.0, strictly behind SAGE2's C11 ABI) across five tightly integrated pillars:

1. **Visual Studio / Xcode-Style Project Creation & Templating Wizard:** Guides authors through working directory setup, project category (`2D`, `2.5D`, `3D`, `Open-World`, `Core`, `Plugin`), technical architecture choices (language stack, target platforms, render tier, physics mode, co-op seams), deterministic config file generation, and optional repository initialization.
2. **Unified Version Control & P2P Collaboration (Git, Jujutsu `jj`, & Radicle Heartwood):** Out-of-process Git and Jujutsu integration, a virtualized searchable commit/change **DAG tree history inspector** with inline diffs, secure OS-backed remote/credential handling (zero plaintext secrets on disk), and first-class **[Radicle / Heartwood](https://github.com/radicle-dev/heartwood)** peer-to-peer repository, gossip sync, and Patch/Issue COB browsing.
3. **Tubular Suite Frontend & Oski Media Pipeline:** Process-isolated suite hub extending SAGE·Lab's Tier-3 `ProcessPlugin` manifest model ([DCC_IMPORT.md](DCC_IMPORT.md)) to interoperate with the eventual **Tubular** software suite and drive **Oski** for media import, color-managed processing, and multi-codec export (**H.264, H.265, AV1, VP9**, and mezzanine formats) with zero GPL/patent-encumbered codecs linked into SAGE2.
4. **Permissive Clean-Room Scintilla (`scintilla.org`) Editor Integration:** Replaces basic `QPlainTextEdit` with core **Scintilla + Lexilla** (permissive **HPND** license) behind a clean-room **MPL-2.0 Qt6 Widgets platform adapter** — explicitly excluding **QScintilla (GPLv3 / Commercial)** — providing IDE-grade syntax lexing, folding, LSP squiggles/calltips, VCS diff gutters, and DAP breakpoint/execution margins.
5. **Single Unified Debug Adapter Protocol (DAP) Client Driving Dual Out-of-Process Sidecars:** One stdio/JSON-RPC 2.0 DAP client orchestrating **`netcoredbg` (MIT)** for managed C# gameplay scripts and **`lldb-dap` (Apache-2.0 with LLVM Exception)** for native C++23 engine code, with strict crash isolation, out-of-process target enforcement, unified Qt6 debug views, symbol/source mapping, and CoreCLR hot-reload coordination.

```mermaid
flowchart TD
    subgraph Lab["SAGE·Lab Process (MPL-2.0 | Dynamic Qt6 Core/Gui/Widgets | Clean-Room Scintilla+Lexilla HPND)"]
        Wiz["Multi-Step Project Wizard\n(2D / 2.5D / 3D + Tech Stack)"]
        Sci["ScintillaQt6 Editor\n(HPND Core + MPL-2.0 Adapter)"]
        VcsUI["VCS & Radicle Docks\n(Searchable DAG Tree, Diff, COBs)"]
        SuiteUI["Tubular Suite & Oski Media Dock\n(Import / Multi-Codec Export Queue)"]
        DbgUI["Unified Qt6 Debug Views\n(Breakpoints, Stacks, Locals, Watch, Console)"]
        Rpc["Shared JsonRpcStdioTransport\n(Content-Length JSON-RPC 2.0 over QProcess)"]
        Proc["Tier-3 ProcessPlugin Runner\n(Manifest + Staging + Cancel)"]
    end

    subgraph Sidecars["Out-of-Process Host Sidecars & CLIs (Isolated Crash & License Boundaries)"]
        Lsp["Roslyn LSP Server\n(MIT: csharp-ls / Roslyn LS)"]
        DapCs["netcoredbg --interpreter=vscode\n(MIT: Managed C# DAP)"]
        DapCpp["lldb-dap\n(Apache-2.0 LLVM-Exc: Native C++23 DAP)"]
        VcsCli["git (External CLI) / jj (Apache-2.0)\n+ rad / radicle-node (MIT/Apache-2.0)"]
        Media["Tubular Suite Tools\n& Oski Media Processor"]
    end

    subgraph Targets["Engine & Runtime Targets (Pure C11 ABI Waist)"]
        Eng["In-Editor Engine Viewport\n(C++23 -fno-exceptions -fno-rtti)"]
        Pie["Isolated Target / PIE Process\n(sage2_player CoreCLR or Native AOT)"]
    end

    Sci <--> Rpc
    DbgUI <--> Rpc
    Rpc <-->|"LSP stdio"| Lsp
    Rpc <-->|"DAP stdio"| DapCs
    Rpc <-->|"DAP stdio"| DapCpp
    VcsUI <-->|"QProcess"| VcsCli
    SuiteUI <--> Proc <-->|"JSON IPC / Staging"| Media
    Lab <-->|"Pure C11 ABI"| Eng
    DapCs -.->|"Debug Managed ALC"| Pie
    DapCpp -.->|"Debug Native DWARF/PDB"| Pie
```

---

## 2. Pillar 1 — Visual Studio / Xcode-Style Project Creation & Templating System

### 2.1 Five-Step Guided Wizard (`ProjectWizardDialog`)

Accessible via **File → New Project…** and from SAGE·Lab's Welcome screen (with 1:1 headless CLI parity via `sage2_cli new`):

| Step | Screen | User Choices & Validation |
| --- | --- | --- |
| **1. Project Type & Template** | Category tabs (**All, 3D, 2.5D, 2D, Open-World, Core, Plugin**), search filter, template cards with preview image, render-tier badge, and supported platforms. | Selecting a template pre-populates sensible defaults for Steps 3–5 while allowing overrides. |
| **2. Identity & Working Directory** | **Project Name**, **Root Namespace / Identifier** (validated C#/C++ identifier), **Organization / Bundle ID** (`com.studio.game`), **Working Directory** picker, *"Create project subfolder"* toggle. | Validates write permissions, non-empty directory collisions, reserved names, and path-length safety across macOS/Linux/Windows. |
| **3. Technical Decisions** | Structured capability toggles (see §2.2): Language Stack, Target Platforms, Render Mode, Physics/2D-3D Mode, World Scale, Co-Op Seams, and Debug/Symbol Profile. | Flags incompatible combinations upfront (e.g., warning if `HYBRID_RT_ON` is default on hardware without RTU, explaining compute-BVH fallback). |
| **4. Version Control & Remotes (Optional)** | VCS selector (**None**, **Git**, **Jujutsu `jj` (Colocated with Git)**, **Jujutsu `jj` (Pure)**), optional Remote URL (`origin`), Credential Provider selector, and optional **Radicle / Heartwood** initialization (`rad init`, visibility, seed nodes). | Never writes secrets to disk; validates `git`/`jj`/`rad` availability on host before enabling options. |
| **5. Config Review & Create** | Expandable preview tree of all generated config files (`sage2.project.json`, `.sln`, `.csproj`, `.gitignore`/`.jjignore`, `.sage2/launch.json`, `Main.sage2scene`) + estimated restore/disk footprint. | Atomic staging creation: rolls back cleanly on failure or cancellation; opens project, exports `.sage2/project.meta.json`, and boots LSP. |

### 2.2 Technical Decisions Matrix

| Decision Axis | Options Exposed in Wizard | Emitted Configuration |
| --- | --- | --- |
| **Project Dimension** | `2D` (Vector SDF / Sprite), `2.5D` (Ortho 3D + `Plane2D`), `3D` (Standard), `3D Open-World` (64-bit LWC + 3D World Partition) | Camera projection default, Jolt `EAllowedDOFs`, scene template, streaming cell config |
| **Language Stack** | `C# 14 (.NET 10)` *(default: CoreCLR hot-reload + Native AOT shipping)*, `C# + Native C++23/C11 Engine Extension`, `Pure C11 Native Gameplay` | `.sln`/`.csproj` with `Sage2.Bindings` + `Sage2.SourceGen`, optional `CMakeLists.txt` + `CMakePresets.json` (private `-fno-exceptions -fno-rtti`) |
| **Target Platforms** | Checkboxes: `macOS arm64 (MoltenVK)`, `Linux x64/arm64 (Vulkan 1.3+)`, `Windows x64 (Vulkan 1.3+)`, `Future KUMO Profile Seam` *(dormant)* | `publishAotRidDefaults` in `sage2.project.json`, RID lockfile stubs (`packages.<rid>.lock.json`), platform CMake preset entries |
| **Render Baseline** | `HYBRID_RT_OFF` *(recommended universal default)*, `HYBRID_RT_ON`, `REFERENCE_PT` *(look-dev)* | `renderMode` in `sage2.project.json` and `Main.sage2scene` |
| **Co-Op Architectural Seams** | Enabled by default ([ADR 0002 §6](decisions/0002-hybrid-gpu-driven-architecture.md#6-architectural-seams-preserved-for-future-online-co-op)): command-frame input, multi-focus streaming, 128-bit persistent GUIDs | `Sage2InputState` command-frame controller template + `SAGE2006` analyzer enforcement |
| **Debug & Symbol Preset** | `Dev Full Symbols` (Portable PDB + `EmitCompilerGeneratedFiles` + DWARF/`.dSYM`) | `.sage2/launch.json` with pre-wired `netcoredbg` and `lldb-dap` profiles |

### 2.3 Generated Project Configuration Files

Every scaffolded workspace produces a transparent, source-control-friendly file set:
- `sage2.project.json` — Canonical SAGE2 project manifest (schema version, category, language stack, target RIDs, render mode, entry scene, VCS/Radicle metadata without secrets, Tubular/Oski media profiles).
- `<Project>.sln`, `Scripts/<Project>.Scripts.csproj`, `global.json`, `NuGet.Config` — Pinned `.NET 10` SDK (`10.0.405` / runtime `10.0.16`), locked restores, Native AOT + Trim analyzers enabled, `<AdditionalFiles Include="../.sage2/project.meta.json" />`.
- `.editorconfig` — C#/C++23/Slang formatting rules read by both Scintilla and external IDEs.
- `.gitignore` (and `.jjignore` when applicable) — Excludes `.sage2/assetdb.sqlite`, `.sage2/project.meta.json`, `build/`, `bin/`, `obj/`, `.cache/`, and local user overrides.
- `.sage2/launch.json` — Declarative DAP launch/attach profiles for `netcoredbg` and `lldb-dap`.
- `.vscode/settings.json` — Optional external-IDE interop pointing to the pinned `.NET 10` SDK.
- `Scenes/Main.sage2scene` & `Scripts/EntryPoint.cs` — Immediately runnable scene + C11 ABI gameplay entry point.

### 2.4 Dual-Purpose Template Package Format

Templates live under `templates/<category>/<template-id>/` and combine `sage2.template.json` (wizard metadata, decision defaults, conditional file rules) with `.template.config/template.json` (standard token substitution compatible with `dotnet new` and `sage2_cli new`). Full 2D/2.5D/3D catalog alignment builds directly on [CSHARP_LSP_AND_TEMPLATES_ROADMAP.md §5](CSHARP_LSP_AND_TEMPLATES_ROADMAP.md#5-complete-2d--25d--3d-template-catalog) (`core-blank`, `3d-first-person`, `3d-third-person`, `3d-open-world`, `3d-vehicle-spline`, `25d-side-scroller`, `25d-topdown-tactics`, `2d-vector-arcade`, `2d-sprite-platformer`, plus `native-plugin`).

---

## 3. Pillar 2 — Version Control: Git, Jujutsu (`jj`), Searchable DAG History & Radicle Heartwood

### 3.1 Out-of-Process VCS Backend Abstraction (`editor/sagelab/vcs/`)

All VCS tools execute strictly **out-of-process via `QProcess`** (zero linking of `libgit2` or GPLv2 `git` code into SAGE·Lab):
- `IVcsBackend` abstracts status, history streaming, diff, commit/describe, branch/bookmark management, fetch, pull, and push across:
  - **`GitBackend`** (`git` external system CLI, porcelain v2 machine-readable output).
  - **`JujutsuBackend`** (`jj` CLI — Apache-2.0 — supporting both **colocated** `.jj`+`.git` and pure `.jj` repos, template-formatted structured output `-T`, working-copy change `@`, `jj describe`, `jj new`, `jj squash`, `jj bookmark`, `jj undo` / `jj op log`, and revset queries).
  - **`RadicleAdapter`** (`rad` + `radicle-node` — dual **MIT / Apache-2.0** — layered cleanly on top of any Git or colocated `jj` repository).

### 3.2 Searchable Log History Inspector with DAG Tree View (`VcsHistoryPanel`)

Built strictly with LGPLv3 `Qt6::Widgets` (`QTreeView` + custom `QAbstractItemModel` + `QStyledItemDelegate` graph lane painter):
- **Virtualized DAG Graph Tree:** Streams commit/change nodes incrementally (`git log --all --topo-order --parents` / `jj log --no-graph -T ...` with topological parent edges computed in a background `QThread`) so repositories with 100k+ commits open in < 100 ms with smooth scrolling.
- **Custom Lane Renderer:** Draws crisp HiDPI multi-branch rails, merge/fork curves, `HEAD`/`@` ring, branch/bookmark chips, tag badges, and Radicle patch-status pills directly in `QStyledItemDelegate::paint()`.
- **Multi-Facet Instant Search Bar:**
  - Full-text commit/change message search (substring or regex).
  - Author / committer filter.
  - Commit SHA or `jj` stable Change-ID prefix jump.
  - File or folder path filter (e.g., inspect history of a specific `.sage2scene` or `.cs` script).
  - Date range and branch/revset filter (supports native `jj` revsets like `mine() & mutable()`).
- **Hierarchical Changed-Files Tree & Scintilla Diff Viewer:** Selecting any commit/change displays modified files as a collapsible directory tree (color-coded Added/Modified/Deleted/Renamed/Conflicted) paired with a read-only **Scintilla** diff pane (`diff` lexer + side-by-side/unified toggle) and "Open File at Revision" / "Annotate (Blame)" actions.

### 3.3 Remotes, Pushing & Zero-Plaintext Credential Architecture

- **Remote Manager (`VcsRemotesDialog`):** Add/edit/remove named remotes (`origin`, `upstream`, `rad`), toggle SSH vs. HTTPS URLs, and run non-mutating reachability checks (`git ls-remote --heads`).
- **Strict Zero-Secret-On-Disk Contract:** SAGE·Lab **never** stores passwords, personal access tokens (PATs), or SSH passphrases inside `sage2.project.json`, `.git/config`, or Qt `QSettings`:
  - **HTTPS:** Delegates to Git's native `git-credential` helper chain (`osxkeychain` on macOS, `manager` on Windows Credential Manager, `libsecret`/Secret Service on Linux). When credentials are needed interactively, SAGE·Lab spawns a single-use `GIT_ASKPASS` bridge displaying a modal Qt password prompt whose buffer is zeroed immediately after handoff.
  - **SSH:** Uses the OS `ssh-agent` / `~/.ssh/config` / hardware security keys, exposing a clean identity-file selector and explicit host-key fingerprint confirmation (never disabling host-key verification).
- **Explicit Push Confirmation:** Pushing is always an intentional user action showing target remote, ref/bookmark delta, commit count, and explicit opt-in confirmation for non-fast-forward (`--force-with-lease`) pushes.

### 3.4 Radicle / Heartwood (`https://github.com/radicle-dev/heartwood`) P2P Integration

[Radicle Heartwood](https://github.com/radicle-dev/heartwood) is a sovereign, peer-to-peer Git collaboration stack (dual-licensed **MIT / Apache-2.0**) comprising the `rad` CLI and the `radicle-node` gossip daemon. Because Radicle stores repositories, identities, patches, and issues inside standard Git objects, it integrates seamlessly with both Git and **colocated Jujutsu (`jj`)** projects:

- **Identity & Daemon Supervision (`RadicleService`):**
  - Detects installed `rad` / `radicle-node` binaries (or optional host-cached Heartwood release), displays the user's `did:key:...` identity and node alias, monitors `radicle-node` liveness/peer count, and offers start/stop/status controls.
  - Passphrase unlocking for the Ed25519 signing key delegates to `ssh-agent` (`rad auth`) — never cached in plaintext by SAGE·Lab.
- **P2P Repository Initialization & Sync:**
  - Integrated into Step 4 of the Project Wizard and the Radicle Dock: runs `rad init` to mint a content-addressed **RID** (`rad:z...`), configure visibility (`public` vs. `private` delegate allowlist), and register preferred seed nodes.
  - One-click **Sync (`rad sync`)**, **Push (`git push rad` / `jj git push --remote rad`)**, and **Seed / Peer Explorer** showing replication status across known peers and seeds.
- **Collaborative Objects (COBs) Browser (`RadicleCobPanel`):**
  - **Patches (P2P Pull Requests):** List open/draft/merged/archived patches (`rad patch list`), inspect revision diffs in Scintilla, post review comments/verdicts, checkout a patch locally for playtesting in SAGE·Lab's viewport, and merge into the default branch.
  - **Issues:** Browse, filter, create, comment on, and link local-first issues (`rad issue`) directly to project assets or scenes — fully functional offline and gossip-synced whenever peers connect.

---

## 4. Pillar 3 — Tubular Suite Frontend & Oski Media Processing Pipeline

### 4.1 Generalized Tier-3 Suite Frontend (`editor/sagelab/suite/`)

SAGE·Lab's Blender/Saltimbocca bridge ([process_plugin.hpp](../editor/sagelab/process_plugin.hpp), [DCC_IMPORT.md](DCC_IMPORT.md)) established a proven, license-safe pattern: discover external host tools via versioned JSON manifests, run them out-of-process via `QProcess` with structured JSON event lines, stage outputs atomically, and hydrate results through SAGE2's C11 ABI.

We generalize that contract into the **Tubular Suite Hub (`TubularHubPanel`)**:
- **Manifest Discovery (`suite.manifest.json`):** Discovers installed **Tubular** suite applications (audio, compositing, grading, rigging, capture, or media tools as the suite grows) along with version ranges, supported file/asset MIME types, and advertised RPC/CLI actions.
- **Bidirectional Asset Round-Tripping:** Right-click any asset, scene, or render capture in SAGE·Lab's Content Browser → **"Open in Tubular…"**; track background suite jobs in a unified non-blocking **Jobs Queue** with live progress bars, structured logs, cancellation (`QProcess::terminate`/`kill`), and automatic AssetDB re-import preserving persistent 128-bit GUIDs and content hashes.
- **Strict Process & Security Boundary:** No Tubular binaries or dynamic libraries are loaded into SAGE·Lab or `engine/`. Project-local hook scripts stay opt-in (disabled by default, matching `DCC_IMPORT.md`).

### 4.2 Oski Media Processing & Multi-Codec Export (`OskiMediaPanel`)

**Oski** plugs into the Suite Hub as the dedicated out-of-process media ingest, transcoding, and mastering backend:

- **Media Import & Analysis:**
  - Probes video/audio/image-sequence inputs via Oski (reporting container, codec, resolution, framerate, bit depth, pixel format, and color metadata: primaries, transfer function, matrix coefficients).
  - Supports ingesting **EXR / PNG / TGA capture sequences** rendered by SAGE2's viewport or path-tracer oracle (M1/M7) alongside external audio/video sources.
  - Automatically transcodes runtime-destined cutscene/video assets into SAGE2's royalty-free runtime playback formats (e.g., **AV1 / VP9 WebM** per [SURREAL_ENGINE_PARITY_PROPOSAL.md](SURREAL_ENGINE_PARITY_PROPOSAL.md) P13) and registers them in SAGE·Lab's AssetDB.
- **Multi-Codec Export Profiles:**
  - Drives Oski out-of-process to export engine captures, cinematics, trailers, and review dailies into:
    - **H.264 (AVC)** — broad compatibility / web / review dailies (8-bit/10-bit, MP4/MOV).
    - **H.265 (HEVC)** — high-efficiency 4K & HDR10 delivery (10-bit PQ Rec.2020, MP4/MKV/MOV).
    - **AV1** — royalty-free modern web & SAGE2 runtime cutscenes (8-bit/10-bit, WebM/MP4/MKV).
    - **VP9** — royalty-free web & broad playback fallback (WebM).
    - **Mezzanine / Lossless** — OpenEXR sequences, FFV1, or editing intermediates for Tubular round-trips.
  - Preserves SAGE2's color pipeline accuracy: passes explicit **ACEScg → Rec.709 SDR** or **ACEScg → Rec.2020 ST.2084 HDR10** tags, hardware-encoder availability flags, bitrate/CRF controls, and audio muxing options.
- **Licensing & Patent Compliance:** Because H.264/H.265 encoders and LGPL/GPL multimedia stacks cannot be statically linked into Apache-2.0 `engine/` or MPL-2.0 `editor/sagelab/`, delegating all encoding/decoding/muxing to **Oski as a separate host-only tool** keeps SAGE2's license boundary and shipping Native AOT player 100% clean.

---

## 5. Pillar 4 — Permissive Clean-Room Scintilla (`scintilla.org`) Integration in Qt6

### 5.1 Licensing Strategy (Explicitly Rejecting QScintilla)

| Component | License | Allowed in SAGE·Lab (MPL-2.0)? |
| --- | --- | --- |
| **QScintilla** (Riverbank Computing) | **GPLv3 / Commercial** | **FORBIDDEN** — incompatible with MPL-2.0 & LGPLv3-clean Qt6 boundary. |
| **Scintilla core** (`scintilla.org` `src/` + `include/`) | **HPND** (Historical Permission Notice and Disclaimer — permissive, MIT-like) | **YES** — vendored as pinned unmodified snapshot via `tools/vendor.py`. |
| **Lexilla** (`scintilla.org` `lexilla/src/` + `lexers/`) | **HPND** (permissive) | **YES** — vendored as pinned unmodified snapshot via `tools/vendor.py`. |
| **SAGE·Lab Qt6 Platform Adapter** (`editor/sagelab/scintilla_qt/`) | **MPL-2.0** (original clean-room SAGE2 code) | **YES** — links only dynamic `Qt6::Core`, `Qt6::Gui`, `Qt6::Widgets` (LGPLv3). |

A CMake build guard will verify that no `QScintilla` library or header is ever configured or linked, mirroring SAGE·Lab's existing `Qt6::Widgets` `SHARED_LIBRARY` enforcement.

### 5.2 Clean-Room Qt6 Adapter Design (`editor/sagelab/scintilla_qt/`)

Scintilla's core C++ engine (`Scintilla::Internal::ScintillaBase` + `Editor` + `Document`) is platform-agnostic and talks to the host toolkit through a compact, well-defined set of pure-virtual platform classes (`Surface`, `Window`, `ListBox`, `Menu`, `Platform`). Implementing these directly against Qt6 Widgets requires roughly ~1,500–2,000 LOC of clean-room MPL-2.0 C++:

- **`ScintillaQt6Widget : public QAbstractScrollArea`:**
  - Inherits/owns a `ScintillaBase` subclass (`ScintillaQt6Backend`) forwarding Qt paint, resize, scrollbar, mouse/wheel/drag-drop, keyboard, focus, clipboard (`QClipboard`), timer (`QTimer`), and IME (`inputMethodEvent` / `inputMethodQuery`) events.
  - Respects `devicePixelRatioF()` for crisp Retina/HiDPI rendering on macOS, Linux Wayland/X11, and Windows.
- **`SurfaceQt6 : public Scintilla::Internal::Surface`:**
  - Implements text measurement and drawing with `QPainter`, `QFont`, `QFontMetricsF`, `QTextLayout` (UTF-8 / ligature-safe), clip rects, alpha rectangles, rounded/squiggle indicators, and pixmap surfaces (`QPixmap`).
- **`ListBoxQt6` & `MenuQt6`:**
  - Lightweight `QListWidget` autocomplete popup (with icon badges for LSP completion kinds: class, method, property, asset GUID) and native `QMenu` context menus.
- **Lexilla (`ILexer5`) Configuration:**
  - Ships built-in lexers for **C# 14** (`cpp` lexer + C# keyword sets), **C++23** (`cpp`), **Slang / GLSL / HLSL** (`cpp` + shader keywords), **JSON**, **CMake**, **Markdown**, and **Diff** (reused for VCS history diffs).
  - Supports layering **LSP semantic tokens** over Lexilla styles so syntax highlighting is instant on file open and refines as Roslyn responds.

### 5.3 Unified Editor Margin, Indicator & Overlay Map (LSP + VCS + DAP)

| Visual Channel | Purpose | Producer |
| --- | --- | --- |
| **Margin 0** | Line numbers | Scintilla |
| **Margin 1 (Symbol)** | Breakpoints (solid red), disabled/unverified (hollow), conditional/hit-count (diamond), logpoint (amber), **current DAP execution arrow (yellow)**, caller-frame arrow (green) | **DAP Client** |
| **Margin 2 (Symbol)** | Code folding chevrons | Lexilla |
| **Margin 3 (Color Bar)** | Live working-tree line diff bars (added/modified/deleted) | **VCS Backend (Git / `jj`)** |
| **Indicators 0–3** | Error/warning squiggles (`INDIC_SQUIGGLEPIXMAP`), unused-symbol fade, matching-symbol highlight, current DAP statement range highlight | **LSP + DAP** |
| **CallTips / Dwell** | `SC_NOTIFICATION_DWELLSTART`: shows LSP type/doc hover when editing, or **live DAP expression evaluation tooltip** (`evaluate(context: "hover")`) when paused at a breakpoint! | **LSP / DAP** |
| **Read-Only Mode** | Virtual/generated files (`Sage2GeneratedRegistry.g.cs`, `Sage2ProjectMeta.g.cs`), DAP `sourceReference` disassembly/library sources, and VCS commit diffs | **LSP / DAP / VCS** |

---

## 6. Pillar 5 — Unified In-Editor DAP Client & Dual Out-of-Process Sidecars

### 6.1 Shared Transport & Single DAP Client (`editor/sagelab/dap/`)

Both `LspClient` and `DapClient` share one battle-tested **`JsonRpcStdioTransport`** (`editor/sagelab/rpc/jsonrpc_stdio.{hpp,cpp}`) handling `Content-Length: N\r\n\r\n` framing over `QProcess` stdin/stdout, partial read buffering, request-ID correlation, per-request deadlines, and clean cancellation.

On top of it sits **`DapClient`** implementing the [Debug Adapter Protocol (DAP)](https://microsoft.github.io/debug-adapter-protocol/) specification:
- **Session Requests:** `initialize`, `launch` / `attach`, `setBreakpoints`, `setFunctionBreakpoints`, `setExceptionBreakpoints`, `configurationDone`, `threads`, `stackTrace`, `scopes`, `variables`, `setVariable`, `evaluate`, `continue`, `next`, `stepIn`, `stepOut`, `pause`, `source`, `modules`, `disconnect`, `terminate`.
- **Session Events:** `initialized`, `stopped`, `continued`, `thread`, `output`, `breakpoint` (verified/moved updates), `module`, `terminated`, `exited`.

**`DapSessionManager`** manages one or more concurrent `DapClient` sessions — allowing single-language debugging (C# only or C++23 only) or **Compound (Mixed-Mode)** debugging where both sidecars run side-by-side against the same target runtime.

### 6.2 Dual Out-of-Process Sidecars

| Role | Sidecar Binary | License | Invocation | Primary Debug Target |
| --- | --- | --- | --- | --- |
| **Managed C# Gameplay** | **`netcoredbg`** (Samsung) | **MIT** | `netcoredbg --interpreter=vscode` | `sage2_player --coreclr ...` or isolated PIE worker hosting `Sage2.Host.dll` + collectible gameplay ALC |
| **Native C++23 Engine** | **`lldb-dap`** (LLVM Project) | **Apache-2.0 with LLVM Exception** | `lldb-dap` | `sage2_player` (CoreCLR host or Native AOT build), engine CTests, or isolated PIE worker (`sage2_engine`) |

### 6.3 Sidecar Lifecycle, Self-Deadlock Prevention & Crash Isolation

1. **Deterministic Lifecycle State Machine (per sidecar):**
   ```
   Idle → Spawning → Initializing → Configuring (push breakpoints) → Running ⇄ Stopped → Detaching → Terminated
                                                                                      ↘ Faulted (sidecar crash)
   ```
   Every session carries a monotonic `uint64_t generation` token so late async callbacks from a terminated or crashed sidecar are silently discarded.
2. **Strict Out-of-Process Target Rule (Zero Editor Self-Deadlock):**
   - Attaching `lldb-dap` (or `netcoredbg`) to SAGE·Lab's **own** PID would freeze the Qt event loop on the very first breakpoint hit, deadlocking the debugger UI itself.
   - Therefore, **`DapSessionManager` explicitly forbids attaching to `QCoreApplication::applicationPid()`**. Debugging always launches or attaches to an isolated target process: either standalone `sage2_player` or an out-of-process **Play-In-Editor (PIE) worker** spawned by SAGE·Lab.
3. **CoreCLR Collectible ALC Hot-Reload Coordination (`netcoredbg`):**
   - When the user edits and saves a `.cs` file during a dev session, SAGE·Lab coordinates with `netcoredbg`:
     - If the target is actively stopped at a breakpoint, prompt *"Resume & Hot-Reload"* or queue the reload until resume.
     - Before triggering the M0.2/M2 unload handshake (`shutdown` → zero `Sage2GameApi` → `alc.Unload()` + `WeakReference` proof), `DapSessionManager` suspends stale breakpoint verification on the outgoing ALC so `netcoredbg` does not pin managed metadata, then re-issues `setBreakpoints` immediately upon the new `module` load event.
4. **Crash Isolation & Watchdog Recovery:**
   - Each sidecar runs in its own OS process with bounded shutdown timeouts (`disconnect` → 1500 ms → `QProcess::terminate()` → 1000 ms → `QProcess::kill()`).
   - If `netcoredbg` or `lldb-dap` crashes unexpectedly (`QProcess::Crashed`), SAGE·Lab catches the signal, logs the exit code and buffered stderr to the Debug Console, strips active execution markers from Scintilla, keeps the editor viewport and unsaved buffers completely intact, and enables immediate one-click session restart.
   - On target process crash while attached under `lldb-dap`, `lldb-dap` intercepts the signal (`SIGSEGV`/`SIGABRT`) cleanly and presents the live crashing stack/locals before the OS terminates the target (complementing P1's out-of-process crash reporter for unattached runs).

### 6.4 Unified Qt6 Debug Views (`editor/sagelab/debug_views.{hpp,cpp}`)

All debug views are pure LGPLv3 `Qt6::Widgets` dockable panels sharing a single unified presentation regardless of which sidecar produced the event:

- **Debug Control Bar:** Launch profile selector (`Play C# (netcoredbg)`, `Play Native C++ (lldb-dap)`, `Play Compound (C# + C++)`, `Attach to Player…`), Start/Continue (`F5`), Pause (`F6`), Step Over (`F10`), Step Into (`F11`), Step Out (`Shift+F11`), Restart, Detach/Stop, and Active Session indicator badge.
- **Breakpoints Dock (`QTreeView`):**
  - Unified table of all project breakpoints across `.cs`, `.cpp`, `.hpp`, and `.h` files, persisted per-workspace in `.sage2/breakpoints.json`.
  - Automatically routes `.cs` breakpoints to `netcoredbg` and `.c`/`.cpp`/`.h`/`.hpp` breakpoints to `lldb-dap` (plus function breakpoints, conditional expressions, hit counts, logpoints, and exception/signal filters).
  - Reflects adapter `verified` state and adjusted line numbers directly in Scintilla Margin 1.
- **Call Stack & Threads Dock (`QTreeView`):**
  - Groups threads by active session (`[C#] Managed` / `[C++] Native`), marks C11 ABI boundary frames (`Sage2EngineApi` / `Sage2GameApi` / `UnmanagedCallersOnly` transitions) with a distinct badge, and jumps Scintilla to the selected frame's source file and line.
- **Locals & Scopes Dock (`QTreeView`):**
  - Lazy-expands DAP `scopes` → `variables` via `variablesReference` with indexed paging (`start`/`count`) so huge EnTT registries or mesh arrays never stall the UI.
  - Supports inline value editing (`setVariable`) and rich type summaries (see §6.5).
- **Watch Dock (`QTreeView`):**
  - Evaluates persistent user expressions via `evaluate(context: "watch")` on every stop event, routed to the currently focused frame's sidecar.
- **Debug Console (`QPlainTextEdit` + command input):**
  - Multiplexes target stdout/stderr, sidecar diagnostics, and interactive REPL expressions (`evaluate(context: "repl")`, including raw LLDB commands in `lldb-dap`).
- **Modules / Assemblies Dock:**
  - Lists loaded managed assemblies (flagging collectible ALC instances) and native shared libraries/binaries along with symbol status (`Symbols Loaded` / `No Symbols`).

### 6.5 Symbol & Source Mapping

| Layer | Build & Symbol Generation | Mapping & Custom Visualizers |
| --- | --- | --- |
| **Managed C# (`netcoredbg`)** | `<DebugType>portable</DebugType>`, `<DebugSymbols>true</DebugSymbols>`, `<EmitCompilerGeneratedFiles>true</EmitCompilerGeneratedFiles>` (outputs `Sage2GeneratedRegistry.g.cs` and `Sage2ProjectMeta.g.cs` to `obj/.../generated/`). | Portable PDB sequence points resolve user `.cs` files and generated `.g.cs` files directly into Scintilla tabs. Supports `justMyCode` toggle and SourceLink/DAP `sourceReference` fallback for SDK frames. |
| **Native C++23 (`lldb-dap`)** | Debug/RelWithDebInfo presets emit DWARF (`-g`; macOS `dsymutil` `.dSYM` bundles; Linux `-gdwarf-5`; Windows MSVC `/Zi` PDBs). Works cleanly with `-fno-exceptions -fno-rtti` (DWARF type info does not require C++ RTTI). | `sourceMap` entries in `.sage2/launch.json` remap build/vendored paths to local workspace paths. Ships an optional LLDB formatter script (`tools/debug/sage2_lldb_summaries.py`) displaying `std::expected<T,E>`, unpacked `Sage2AssetHandle` (`[type|gen|slot]`), `Sage2Entity`, and `AssetPool<T>` cleanly in the Locals view. |
| **Unified `SourceResolver`** | Resolves `frame.source` in order: (1) local workspace path → (2) `sourceMap` rewritten path → (3) generated `.g.cs` output path → (4) DAP `source(sourceReference)` virtual buffer opened read-only in Scintilla. | Guarantees zero dead clicks when stepping across user code, generated SourceGen glue, or engine internals. |

---

## 7. Permissive Bundling, Provenance & Licensing Compliance

Every component obeys SAGE2's strict licensing architecture: **Apache-2.0** for `engine/`, **MPL-2.0** for `editor/sagelab/`, **LGPLv3 dynamic-only** for `Qt6::Core`/`Gui`/`Widgets`, and **zero GPL contamination**.

| Component | Upstream License | Integration Mode | Bundling & Provenance Policy |
| --- | --- | --- | --- |
| **SAGE2 Engine (`engine/`)** | Apache-2.0 | Native C++23 static/shared target | Zero editor, Qt, SQLite, Scintilla, LSP, DAP, VCS, or media codec dependencies. |
| **SAGE·Lab (`editor/sagelab/`)** | MPL-2.0 | Qt6 Widgets executable | Dynamic `Qt6::Core`, `Qt6::Gui`, `Qt6::Widgets` only (enforced by CMake `FATAL_ERROR`). |
| **Scintilla + Lexilla** (`scintilla.org`) | **HPND** (Permissive) | Vendored source + clean-room MPL-2.0 Qt6 adapter | Pinned archive/tree SHA-256 in `vendor/manifest.json` via `tools/vendor.py`; license copied to notices. **QScintilla (GPLv3) explicitly banned by CMake audit.** |
| **`netcoredbg`** (Samsung) | **MIT** | Out-of-process DAP sidecar (`QProcess`) | Optional host-cached or bundled binary pinned by SHA-512 per OS/arch in `sdk/dap-tools.json`; MIT notice included in `THIRD_PARTY_NOTICES`. |
| **`lldb-dap`** (LLVM) | **Apache-2.0 w/ LLVM Exception** | Out-of-process DAP sidecar (`QProcess`) | Auto-discovered from system/Xcode/LLVM toolchain or host-cached pinned binary in `sdk/dap-tools.json`; LLVM Apache-2.0 notice included. |
| **Roslyn LSP (`csharp-ls` / Roslyn LS)** | **MIT** | Out-of-process LSP sidecar (`QProcess`) | Host-cached pinned tool in `sdk/lsp-tool.json` using pinned `.NET 10` SDK; MIT notice included. |
| **Radicle Heartwood (`rad`, `radicle-node`)** | **MIT / Apache-2.0** | Out-of-process CLI / daemon (`QProcess`) | System discovery or optional pinned host download; MIT/Apache-2.0 notices included. |
| **Jujutsu (`jj`)** | **Apache-2.0** | Out-of-process CLI (`QProcess`) | System discovery or optional pinned host binary; Apache-2.0 notice included. |
| **Git (`git`)** | **GPLv2** | **External system CLI only** (`QProcess`) | **Never bundled or linked.** Invoked strictly as an external user-installed OS binary. |
| **Tubular Suite & Oski** | Separate host packages | **Tier-3 `ProcessPlugin` manifest** (`QProcess`) | Never bundled or linked into `engine/` or `editor/sagelab/`; isolates H.264/H.265/AV1/VP9 codec & patent boundaries completely. |

**Automated Compliance Gates:** Every build runs a provenance & linkage audit verifying: (1) Qt6 remains strictly shared `Core`/`Gui`/`Widgets`, (2) zero symbols or headers from `QScintilla` exist, (3) shipping Native AOT players link zero Qt, SQLite, Scintilla, DAP, LSP, or media libraries, and (4) `THIRD_PARTY_NOTICES` includes exact notices for every bundled HPND/MIT/Apache-2.0 component.

---

## 8. Phased Implementation Roadmap (Gates W0–W6)

Designed to dovetail cleanly with [CSHARP_LSP_AND_TEMPLATES_ROADMAP.md](CSHARP_LSP_AND_TEMPLATES_ROADMAP.md) (`L0`–`L5`) and [ROADMAP.md](ROADMAP.md) (`M9`–`M11`):

| Gate | Deliverable | Dependencies | Measurable Exit Criteria |
| --- | --- | --- | --- |
| **W0** | **Shared `JsonRpcStdioTransport` & Tool/Vendor Pinning:** Reusable `QProcess` JSON-RPC 2.0 framing layer, `sdk/dap-tools.json` + `sdk/lsp-tool.json` SHA-512 manifests, CMake QScintilla-ban & notice audit. | M0.3, M5 | CTest verifies framed JSON-RPC round-trip, partial-chunk reassembly, timeout/cancel, crash recovery, and vendor/license audit passes. |
| **W1** | **Clean-Room Scintilla + Lexilla Qt6 Widget (`scintilla_qt/`):** Vendored HPND Scintilla/Lexilla + MPL-2.0 `ScintillaQt6Widget` (`SurfaceQt6`, `ListBoxQt6`, `MenuQt6`), C#/C++23/Slang/JSON/Diff lexing, LSP/VCS/DAP margin & indicator layers. | W0, L2 | Live Qt6 test renders C#/C++/Slang with HiDPI scaling, folding, squiggles, gutter symbols, and calltips; CMake verifies zero QScintilla and shared LGPLv3 Qt6 only. |
| **W2** | **Visual Studio / Xcode-Style Multi-Step Project Wizard:** 5-step `ProjectWizardDialog` (2D/2.5D/3D categories, technical decisions matrix, config generation, optional VCS init) + CLI `sage2_cli new` parity. | L0, L1, L4 | CI matrix instantiates every template category across language/render options, verifies JIT + Native AOT builds, 60-tick run, and zero LSP errors. |
| **W3** | **Unified VCS (Git + `jj`), Searchable DAG Tree History, Credentials & Radicle Heartwood:** `GitBackend`, `JujutsuBackend`, virtualized `VcsHistoryPanel` DAG + search + Scintilla diff, OS credential helpers, and `RadicleService` + Patch/Issue COB browser. | W1 | Automated CTests verify Git + colocated `jj` init/commit/history-search/diff, zero plaintext secrets on disk, and `rad` CLI/node status & patch listing on a local test repo. |
| **W4** | **Unified DAP Client + `netcoredbg` (C#) Sidecar & Debug Views:** `DapClient`, `DapSessionManager`, Breakpoints/CallStack/Locals/Watch/Console/Modules docks, Portable PDB + `.g.cs` source mapping, and CoreCLR ALC hot-reload coordination. | W0, W1, L3 | Automated headless CTest drives `netcoredbg` against `sage2_player --coreclr`: hits a C# breakpoint in `MarbleController.cs`, inspects locals/watch, steps, verifies hot-reload detach/rebind, and survives simulated sidecar `SIGKILL`. |
| **W5** | **`lldb-dap` (C++23) Sidecar, Compound Debugging & Engine Formatters:** Native C++23 launch/attach (with self-PID deadlock rejection), DWARF/`.dSYM`/PDB mapping, `sage2_lldb_summaries.py`, and side-by-side C#/C++ Compound debugging across the C11 ABI boundary. | W4 | Automated headless CTest drives `lldb-dap` against `sage2_player`: rejects self-PID attach, hits C++23 breakpoint in `engine/`, formats `Sage2AssetHandle` & `std::expected`, steps cleanly, and verifies sidecar crash isolation. |
| **W6** | **Tubular Suite Frontend & Oski Media Pipeline:** Generalized Tier-3 `ProcessPlugin` suite hub, `TubularHubPanel`, `OskiMediaPanel` ingest/color-tag inspection, async H.264/H.265/AV1/VP9 export queue with cancel/atomic staging. | M11 / DCC pattern | Automated CTest drives a mock/reference Oski manifest worker: validates protocol v1 framing, color-space metadata preservation, cancellation cleanup, AssetDB re-import, and zero codec linkage in `engine/` or `editor/sagelab/`. |

---

## 9. Summary of Architectural Invariants Preserved

- **Zero runtime bloat:** Shipping Native AOT players never touch Qt, SQLite, Scintilla, LSP, DAP, Git/`jj`/Radicle, Tubular, or Oski.
- **Zero GPL contagion:** QScintilla is prohibited; Git is external CLI only; all bundled/vendored editor components are strictly **MPL-2.0, Apache-2.0 (w/ LLVM Exception), MIT, HPND, or dynamic LGPLv3 Qt6**.
- **Single protocol spine:** One `JsonRpcStdioTransport` powers LSP (`csharp-ls`/Roslyn) and both DAP sidecars (`netcoredbg` + `lldb-dap`); one Tier-3 `ProcessPlugin` pattern powers Blender/Saltimbocca, Tubular Suite tools, and Oski media processing.
- **Crash-resilient by construction:** Every external tool, debugger, language server, VCS binary, and media encoder executes in an isolated process so a fault in any tool can never corrupt an open SAGE·Lab scene or lose unsaved work.
