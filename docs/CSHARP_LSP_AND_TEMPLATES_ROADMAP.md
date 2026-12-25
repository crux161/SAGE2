# C# LSP IDE Integration & 2D/3D Project Templates — Proposal & Roadmap

**Status:** Proposal & phased roadmap (architectural design; no engine or editor code modified).  
**Baseline:** SAGE2 commit `e714575` (M0–M8 complete on macOS arm64, M9 Field Bus complete, M10–M11 planned; [ROADMAP.md](ROADMAP.md), [SCRIPTING.md](SCRIPTING.md), [ADR 0001](decisions/0001-sage2-architecture.md), [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md)).  
**Legacy reference:** SAGE v1 Waka LSP ([`legacy/sage/vendor/waka/tools/waka_lsp.cpp`](../legacy/sage/vendor/waka/tools/waka_lsp.cpp)) — reference only, never a build dependency.

---

## 1. Executive Summary & Plausibility

In SAGE v1 (C99), scripting used Waka (a custom Luau dialect), which required authoring and maintaining a bespoke C++ Language Server (`waka-lsp`) with custom `.digest.waka` files for diagnostics, hover, completion, go-to-definition, find-references, and effect quick-fixes.

In SAGE2, gameplay scripting is standard **C# 14 / .NET 10** ([Directory.Build.props](../sdk/csharp/Directory.Build.props)) paired with a **Roslyn Incremental Source Generator** ([ScriptRegistrationGenerator.cs](../sdk/csharp/Sage2.SourceGen/ScriptRegistrationGenerator.cs)) that already emits compile-time `SAGE2001`–`SAGE2003` diagnostics and zero-reflection C11 ABI registration code.

**Plausibility verdict: Very high — cleaner, lower-maintenance, and deeper than `waka-lsp`.**

1. **No custom C# parser or typechecker:** Running a standard MIT-licensed Roslyn LSP server (**`Microsoft.CodeAnalysis.LanguageServer`** or **`csharp-ls`**) as an out-of-process child of SAGE·Lab delivers full C# 14 IntelliSense, signature help, hover, go-to-definition (including into generated `.g.cs` files), find-references, rename, Native AOT/trim diagnostics (`IL2xxx`/`IL3xxx`), and `Sage2.SourceGen` diagnostics out of the box.
2. **Engine-live "digest" parity via Roslyn `<AdditionalFiles>`:** SAGE·Lab exports a lightweight metadata snapshot (`.sage2/project.meta.json` — Asset GUIDs/names, scenes, input actions, biome/tag names) referenced via `<AdditionalFiles>` in the user's `.csproj`. `Sage2.SourceGen` consumes it via `AdditionalTextsProvider` to generate strongly typed constants (`Sage2Assets.*`, `Sage2Scenes.*`, `Sage2Inputs.*`), live typo diagnostics, and Roslyn `CodeFixProvider` quick-fixes — working identically inside **SAGE·Lab** and external IDEs (**VS Code, Rider, Neovim, Zed**).
3. **Zero architectural compromise:** The LSP server runs strictly out-of-process via `QProcess` stdio JSON-RPC 2.0 inside `editor/sagelab/` (reusing the exact process-isolation model proven by [process_plugin.hpp](../editor/sagelab/process_plugin.hpp) for Blender/Saltimbocca). Nothing enters `engine/` (`-fno-exceptions -fno-rtti`), the C11 ABI waist, Qt's LGPLv3 module allowlist (`Core`, `Gui`, `Widgets`), or shipping Native AOT players.
4. **Unified Project Templates for 2D / 2.5D / 3D:** Packaging starter projects as dual-purpose templates (`templates/<category>/<id>/`) lets SAGE·Lab's **File → New Project…** wizard and the CLI (`dotnet new` / `sage2_cli new`) scaffold ready-to-run, hot-reloadable, Native-AOT-exportable projects across 3D, 2.5D, and pure 2D game categories.

---

## 2. System Architecture

```mermaid
flowchart LR
    subgraph Editor["SAGE·Lab (Qt6 Core/Gui/Widgets, MPL-2.0)"]
        Wizard["New Project Wizard\n(2D / 2.5D / 3D Templates)"]
        CodeUI["ScriptEditor Dock\n(QPlainTextEdit + Problems)"]
        LspCli["LspClient\n(QProcess JSON-RPC 2.0)"]
        AssetDB["SQLite AssetDB & Scene Model"]
        Builder["Incremental Build Runner\n(QProcess dotnet build)"]
    end

    subgraph HostTools["Host-Only Out-of-Process Tooling"]
        LSP["Roslyn LSP Server\n(csharp-ls / Roslyn LanguageServer)"]
        SG["Sage2.SourceGen + Analyzers\n(SAGE2xxx + CodeFixes + *.g.cs)"]
        ExtIDE["External IDE\n(VS Code / Rider / Neovim)"]
    end

    subgraph Runtime["Engine & Dual-Mode C# Runtime (C11 ABI)"]
        Meta[".sage2/project.meta.json"]
        CoreCLR["CoreCLR Collectible ALC\n(Dev Hot-Reload)"]
        AOT["Native AOT Shared Lib\n(Zero-CoreCLR Shipping)"]
    end

    Wizard --> Meta
    AssetDB -->|"Update on asset/scene change"| Meta
    CodeUI <--> LspCli
    LspCli <-->|"LSP stdio JSON-RPC"| LSP
    ExtIDE <-->|"Same .sln / .csproj"| LSP
    LSP --> SG
    Meta -->|"<AdditionalFiles>"| SG
    CodeUI -->|"Ctrl+S"| Builder
    Builder -->|"JIT DLL"| CoreCLR
    Builder -->|"PublishAot=true"| AOT
```

### Key Architectural Contracts (Non-Negotiable)

| Constraint | How This Roadmap Enforces It |
| --- | --- |
| **Engine C++23 `-fno-exceptions -fno-rtti`** | LSP client, template wizard, and `.csproj` orchestration live exclusively in `editor/sagelab/` and `tools/`. Zero LSP code enters `engine/`. |
| **Pure C11 ABI Waist** | SAGE·Lab continues talking to `engine/` solely through `include/sage2/sage2_*_abi.h`. Script registration uses the existing `Sage2GameplayApi` / `Sage2GeneratedRegistry` contract. |
| **LGPLv3-Clean Qt6 Widgets** | The embedded code editor uses `QPlainTextEdit`, `QSyntaxHighlighter`, `QTextEdit::ExtraSelection`, `QListWidget`, `QDialog`, and `QProcess` (`Qt6::Core`, `Qt6::Gui`, `Qt6::Widgets` shared libraries only — **no QML, no Qt WebEngine, no GPL modules**). |
| **Zero SQLite / Zero CoreCLR in Shipping** | `.sage2/project.meta.json` and SQLite AssetDB exist only during authoring/cooking. Shipping exports use `PublishAot=true` + flat binary manifests (M2/M11). |
| **Pinned Offline-Friendly .NET 10 SDK** | Both SAGE·Lab's `LspClient` and generated `.vscode/settings.json` invoke SAGE2's pinned `.cache/dotnet/dotnet` (10.0.405 / runtime 10.0.16) and locked NuGet caches (`NuGet.Config`). |
| **ADR 0002 Co-Op Seams** | Every starter template consumes structured command-frame input (`Sage2InputState`), avoids global OS polling in scripts, and keeps authoritative gameplay distinct from cosmetic visuals. |

---

## 3. Canonical Project & Metadata Schemas

### 3.1 User Project Directory Layout

```text
MyGame/
  sage2.project.json            # Project config (engine version, render profile, entry scene, script project)
  MyGame.sln                    # Standard .NET 10 solution (works in SAGE·Lab, VS Code, Rider, VS)
  global.json                   # Pins .NET 10 SDK matching SAGE2
  NuGet.Config                  # Points to local SAGE2 SDK feed + optional cache
  .sage2/
    project.meta.json           # Generated by SAGE·Lab AssetDB/Scene model (gitignored)
    assetdb.sqlite              # Editor-only SQLite Asset DB (gitignored)
  Scripts/
    MyGame.Scripts.csproj       # References Sage2.Bindings + Sage2.SourceGen (Analyzer) + AdditionalFiles
    EntryPoint.cs               # C11 Sage2GameApi bridge + Sage2GeneratedRegistry.RegisterAll
    GameMode.cs                 # Template-specific starter gameplay script(s)
  Scenes/
    Main.sage2scene             # Starter scene (camera, lighting/atmosphere, entities)
  Assets/
    ...                         # Starter textures/meshes/audio/biomes
```

### 3.2 `sage2.project.json` (Project Manifest)

```json
{
  "schemaVersion": 1,
  "name": "MyGame",
  "category": "3d-fps",
  "engineAbiVersion": 1,
  "renderMode": "HYBRID_RT_OFF",
  "entryScene": "Scenes/Main.sage2scene",
  "scriptSolution": "MyGame.sln",
  "scriptProject": "Scripts/MyGame.Scripts.csproj",
  "scriptAssembly": "MyGame.Scripts",
  "hotReloadOnSave": true,
  "publishAotRidDefaults": ["osx-arm64", "linux-x64", "win-x64"]
}
```

### 3.3 `.sage2/project.meta.json` (Engine-to-Roslyn Digest Sidecar)

Replaces Waka's `.digest.waka` files with a deterministic JSON sidecar consumed by `Sage2.SourceGen` via `<AdditionalFiles Include="../.sage2/project.meta.json" />`:

```json
{
  "schemaVersion": 1,
  "assets": [
    { "id": "Mesh.PlayerMarble", "guid": "0x0010000000000001", "type": "Mesh", "path": "Assets/marble.glb" },
    { "id": "Mat.Obsidian", "guid": "0x0010000000000002", "type": "Material", "path": "Assets/obsidian.mat" }
  ],
  "scenes": [
    { "id": "Main", "path": "Scenes/Main.sage2scene" }
  ],
  "inputActions": ["Jump", "Interact", "Reset"],
  "biomes": ["Coast", "Forest", "Citadel"]
}
```

`Sage2.SourceGen` emits `Sage2ProjectMeta.g.cs` containing `public static class Sage2Assets`, `Sage2Scenes`, `Sage2Inputs`, and `Sage2Biomes` with `const ulong` GUIDs and UTF-8 `ReadOnlySpan<byte>` literals — zero runtime reflection, zero allocations, 100% Native AOT compatible, and instant autocomplete in every Roslyn IDE.

---

## 4. Phased Implementation Roadmap (Gates L0–L5)

Each gate follows SAGE2's evidence-first rule: automated CTests and (for UI/runtime gates) live verification captures must pass and be recorded under `docs/evidence/` before promoting a gate.

### Gate L0 — Project Manifest, Local SDK Packaging & Workspace Scaffolding
**Goal:** Establish a clean, self-contained project format outside `sdk/csharp/Sage2.SampleGame/` so user games compile in both CoreCLR JIT and Native AOT against SAGE2's pinned `.NET 10` SDK.

- [ ] Define `sage2.project.json` schema and C++ parser/validator in `editor/sagelab/project_manifest.{hpp,cpp}` (and shared CLI helper).
- [ ] Pack `Sage2.Bindings` and `Sage2.SourceGen` into a deterministic local SDK/NuGet feed (`build/sdk-feed/` or `sdk/packages/`) consumed by user `.csproj` files without relative paths into engine internals.
- [ ] Add **File → Open Project…** / **Recent Projects** in SAGE·Lab loading `sage2.project.json`, opening its `entryScene`, and wiring its script assembly into the CoreCLR hot-reload host.
- [ ] Ensure generated `.csproj` enables `IsAotCompatible`, `EnableTrimAnalyzer`, `EnableAotAnalyzer`, `TreatWarningsAsErrors`, and locked NuGet restores.

**Exit Gate L0:** CTest creates a standalone temporary project outside the repo tree, builds JIT + Native AOT (`PublishAot=true`) cleanly against the local SDK feed, runs 60 headless ticks in both modes, and verifies zero SQLite/CoreCLR linkage in the AOT output.

---

### Gate L1 — `Sage2.SourceGen` Metadata Bridge, Diagnostics & Roslyn CodeFixes
**Goal:** Match and exceed `waka-lsp`'s domain-specific diagnostics, digest-backed completions, and effect quick-fixes inside standard Roslyn so every C# IDE benefits immediately.

- [ ] Wire SAGE·Lab's SQLite AssetDB and Scene model to emit `.sage2/project.meta.json` atomically on asset import, rename, delete, or scene save.
- [ ] Extend `Sage2.SourceGen` with an `AdditionalTextsProvider` pipeline reading `.sage2/project.meta.json` and generating `Sage2ProjectMeta.g.cs` (`Sage2Assets`, `Sage2Scenes`, `Sage2Inputs`, `Sage2Biomes`) with deterministic ordering.
- [ ] Add compile-time diagnostics in `Sage2.SourceGen` / `Sage2.Analyzers`:
  - `SAGE2001`–`SAGE2003` (existing `[Sage2Script]` / `[Sage2Inspect]` checks).
  - `SAGE2004`: Unknown asset/scene reference in `[Sage2AssetRef("...")]` or metadata-checked calls.
  - `SAGE2005`: Disallowed reflection or non-AOT API usage in gameplay hot paths.
  - `SAGE2006`: Direct OS/window polling inside `fixed_update` (enforcing ADR 0002 command-frame input seam).
- [ ] Implement Roslyn `CodeFixProvider` quick-fixes (matching `waka-lsp` quick-fix ergonomics):
  - Auto-add `public partial` to `[Sage2Script]` classes (`SAGE2001`).
  - Clamp/swap inverted `[Sage2Inspect(Min, Max)]` ranges (`SAGE2003`).
  - Scaffold missing `EntryPoint` / lifecycle boilerplate or suggest nearest valid asset ID (`SAGE2004`).

**Exit Gate L1:** `dotnet test` Roslyn generator/analyzer/codefix test suite verifies deterministic `.g.cs` output, all `SAGE2001`–`SAGE2006` diagnostics, code-fix transformations, and zero incremental-generator cache invalidations on unrelated edits.

---

### Gate L2 — Out-of-Process C# LSP Client in SAGE·Lab
**Goal:** Give SAGE·Lab a reliable, non-blocking, host-only LSP client talking to a pinned Roslyn LSP server over `QProcess`.

- [ ] Select and pin the host-only LSP server binary (recommended: **`Microsoft.CodeAnalysis.LanguageServer`** or **`csharp-ls`** pinned by SHA-512 in `sdk/lsp-tool.json`, installed into `.cache/lsp/` alongside `.cache/dotnet/` — never vendored into `engine/`).
- [ ] Implement `editor/sagelab/lsp_client.{hpp,cpp}` (MPL-2.0, `Qt6::Core` only):
  - `QProcess` lifecycle management, bounded startup/request timeouts, crash recovery/restart backoff, and generation counters (same discipline as `ProcessPlugin`).
  - `Content-Length` framed JSON-RPC 2.0 transport over stdin/stdout using `QJsonDocument`.
  - Workspace & document lifecycle: `initialize`, `initialized`, `workspace/didChangeWatchedFiles` (for `.sage2/project.meta.json` updates!), `textDocument/didOpen`, `didChange` (incremental), `didSave`, `didClose`, `shutdown`/`exit`.
  - Feature requests: `publishDiagnostics`, `completion` + `completionItem/resolve`, `hover`, `signatureHelp`, `definition`, `references`, `codeAction`, `rename`, and optional `semanticTokens/full`.

**Exit Gate L2:** Headless CTest launches `LspClient` against a temporary Gate L0 project, verifies:
1. Clean `initialize` handshake and workspace load.
2. Live `SAGE2001` diagnostic emitted within bounded timeout upon introducing a non-`partial` `[Sage2Script]` class, and cleared when fixed.
3. `textDocument/completion` returns both `Sage2.Bindings` members and generated `Sage2Assets.*` symbols from `.sage2/project.meta.json`.
4. `textDocument/definition` resolves into `Sage2GeneratedRegistry.g.cs` / `Sage2ProjectMeta.g.cs`.
5. Clean `shutdown` with zero orphan child processes.

---

### Gate L3 — Embedded Qt6 Script Editor Dock & Save → Build → Hot-Reload Loop
**Goal:** Provide a fast, cohesive in-editor coding experience in SAGE·Lab while keeping external IDEs (VS Code, Rider, Neovim) first-class citizens.

- [ ] Add `editor/sagelab/script_editor.{hpp,cpp}` (Qt6 Widgets only — zero QML, zero WebEngine):
  - Tabbed `QPlainTextEdit` editor with line-number + diagnostic-marker gutter and C# `QSyntaxHighlighter` (optionally upgraded by LSP semantic tokens).
  - Inline error/warning squiggly underlines via `QTextEdit::ExtraSelection` + hover diagnostic/type tooltips.
  - Completion popup (`QListWidget`) triggered on `.` / `Ctrl+Space` with doc preview and snippet insertion.
  - `F12` Go-to-Definition (opens target `.cs` or read-only generated `.g.cs` tab), `Shift+F12` Find References, `Ctrl+.` CodeAction quick-fix menu, `F2` Rename Symbol.
- [ ] Add a **Problems** panel (integrated with SAGE·Lab's bottom dock beside Console/Telemetry) showing live `publishDiagnostics` from LSP and `dotnet build` with click-to-jump.
- [ ] Wire **Save (`Ctrl+S`) → Incremental `QProcess` `dotnet build` → CoreCLR Collectible ALC Hot-Reload**:
  - Builds JIT flavor cleanly without blocking the UI thread.
  - On build failure: keeps the last good gameplay assembly running and surfaces diagnostics in Problems + squiggles.
  - On build success: executes the M0.2/M2 unload handshake (`shutdown` → zero `Sage2GameApi` → `alc.Unload()` + `WeakReference` collection → load fresh DLL → re-sync Inspector).
- [ ] Add **"Open Project in External IDE"** menu action generating/updating `.vscode/settings.json` (pointing to `.cache/dotnet/dotnet`) and launching the user's configured IDE, while `QFileSystemWatcher` triggers hot-reload when external saves land.

**Exit Gate L3:** Live SAGE·Lab verification (macOS arm64; Linux/Windows as hosts qualify) demonstrating editing a `[Sage2Inspect]` property in the Script Editor dock, triggering a `SAGE2003` squiggle, applying a quick-fix, saving, observing automatic ALC hot-reload with Inspector refresh, zero Qt LGPLv3 audit violations, and zero leaked ALCs.

---

### Gate L4 — Unified Project Template System & SAGE·Lab New Project Wizard
**Goal:** Enable authors to create runnable, structured 3D, 2.5D, and 2D projects in seconds from either SAGE·Lab or CLI.

- [ ] Create `templates/` repository directory using a single canonical template package layout:
  - `sage2.template.json` (ID, display name, category `Core` / `3D` / `2.5D` / `2D`, summary, default `Sage2RenderMode`, feature tags, preview thumbnail).
  - `.template.config/template.json` (standard `dotnet new` substitution metadata for `ProjectName`, `Namespace`, `RenderMode`).
  - Complete starter `sage2.project.json`, `.sln`, `Scripts/*.csproj`, `Scripts/*.cs`, `Scenes/Main.sage2scene`, and minimal starter assets.
- [ ] Implement template instantiator in `tools/sage2_templates` (usable by both SAGE·Lab and `sage2_cli new <template> <name> --out <dir>`), supporting offline creation from local caches.
- [ ] Build SAGE·Lab's **File → New Project…** wizard (`editor/sagelab/project_wizard.{hpp,cpp}`, `QDialog`):
  - Category filter tabs (**All / 3D / 2.5D / 2D**), template cards with description & hardware/render requirements, project name/path validation, render-mode selector (`HYBRID_RT_OFF` / `HYBRID_RT_ON` / `REFERENCE_PT`), and "Initialize local Git repo" checkbox.
  - Automatically runs initial restore/metadata export, opens `Main.sage2scene`, and starts `LspClient`.
- [ ] Ship the **Phase-1 Template Set** (all backed by capabilities already present in SAGE2 M0–M9):
  1. `core-blank` — Blank Project
  2. `3d-third-person` — 3D Third-Person Physics / Action (generalized from `MarbleController.cs`)
  3. `3d-open-world` — 3D Open-World / Multi-Biome Starter (M8 World Partition + Biome Graph + M9 Field Bus)
  4. `3d-vehicle-spline` — 3D Spline Track / Physics Vehicle (M4 RMF Splines + Jolt + M4 Vector HUD)
  5. `25d-side-scroller` — 2.5D Side-Scroller / Platformer (Ortho/narrow-FOV camera + Z-locked Jolt + lit 3D layers)
  6. `2d-vector-arcade` — Pure 2D Vector / SDF Arcade & UI (`Sage2OverlayApi` SDF shapes + Bézier text)

**Exit Gate L4:** Automated CI matrix test instantiates **every** shipped template into a temp directory, verifies:
1. Valid `sage2.project.json` and `Main.sage2scene` load cleanly in SAGE2.
2. `dotnet build` (JIT) + `dotnet publish` (Native AOT) succeed with zero warnings.
3. 60-tick headless run + CoreCLR unload/reload cycle pass for every template.
4. `LspClient` initializes cleanly with zero diagnostics on freshly scaffolded template scripts.

---

### Gate L5 — Complete 2D/3D Template Catalog & Targeted 2D Engine Enablers
**Goal:** Close the remaining gaps for first-class 2D/2.5D and FPS/Tactics templates without distorting SAGE2's Vulkan 1.3+ / 3D open-world core.

- [ ] **Lightweight 2D/2.5D Engine Enablers** (aligned with [SURREAL_ENGINE_PARITY_PROPOSAL.md](SURREAL_ENGINE_PARITY_PROPOSAL.md) P5, P10, P12):
  - **Orthographic Camera Projection** option on camera structs (Reverse-Z linear depth) — unlocks true 2D, 2.5D side-scroller, and isometric/tactics views as well as SAGE·Lab quad-viewports.
  - **Planar 2D Constraint Flag** on `Sage2PhysicsBodyDesc` (leveraging Jolt's native `EAllowedDOFs::Plane2D` — zero second physics engine required!).
  - **Textured Quad / Sprite Atlas Batch Primitive** in `Sage2OverlayApi` (or a thin Vulkan 2D sprite pass) + simple tile-chunk helper so 2D templates are not limited to untextured SDF primitives.
  - **Kinematic Character Controller** (P5 / M10 `JPH::CharacterVirtual`) for first-person and third-person templates.
- [ ] Ship the **Phase-2 Template Set** completing the 8-template catalog:
  7. `3d-first-person` — 3D First-Person (FPS / Exploration / Immersive Sim)
  8. `25d-topdown-tactics` — 2D/2.5D Top-Down / Isometric Action or Tactics (cursor ray-to-plane aiming, click-to-move, arena triggers, vector HUD)
  - Upgrade `2d-vector-arcade` and add optional `2d-sprite-platformer` once textured sprite quads + `EAllowedDOFs::Plane2D` land.

**Exit Gate L5:** All templates pass the Gate L4 automated matrix (instantiate → JIT build → AOT build → 60-tick + hot-reload → zero-diagnostic LSP check) plus visual render captures verifying orthographic Reverse-Z rendering and planar 2D Jolt locking.

---

## 5. Complete 2D / 2.5D / 3D Template Catalog

| ID | Category | Name | Engine Foundations Used | Gate |
| --- | --- | --- | --- | --- |
| `core-blank` | Core | **Blank Project** | C11 ABI, `EntryPoint.cs`, empty scene, default camera, JIT + Native AOT | L4 |
| `3d-third-person` | 3D | **3D Third-Person Action** | Jolt physics, orbit spring-arm camera, `[Sage2Inspect]` tuning, triggers, M4 HUD | L4 |
| `3d-open-world` | 3D | **3D Open-World Multi-Biome** | M8 64-bit LWC + 3D World Partition + Biome Graph + Hillaire sky + M9 Field Bus | L4 |
| `3d-vehicle-spline` | 3D | **3D Spline Track / Vehicle** | M4 RMF spline extrusion, Jolt rigid/raycast body, M4 GPU vector speedometer | L4 |
| `25d-side-scroller` | 2.5D | **2.5D Side-Scroller Platformer** | Planar-locked Jolt (`Plane2D`), jump buffer/coyote-time script, lit 3D parallax layers | L4 (upgrades in L5) |
| `2d-vector-arcade` | 2D | **2D Vector / SDF Arcade & UI** | M4 `Sage2OverlayApi` GPU 2D SDF shapes + 3× supersampled Bézier text, fixed-tick loop | L4 |
| `3d-first-person` | 3D | **3D First-Person (FPS / Sim)** | P5/M10 `CharacterVirtual`, mouse-look, ray-pick interact, Look-Dev lighting + crosshair | L5 |
| `25d-topdown-tactics` | 2.5D / 2D | **Top-Down / Isometric Tactics** | True orthographic Reverse-Z camera, cursor ray-to-plane, selection outlines, vector UI | L5 |
| `2d-sprite-platformer` | 2D | **2D Sprite / Tilemap Starter** | Textured sprite/atlas quads, orthographic Reverse-Z camera, Jolt `Plane2D` | L5 |

> **Honest scope note on 2D:** SAGE2's core renderer is Vulkan 1.3+ and its physics engine is Jolt (`JPH_DOUBLE_PRECISION`). Rather than bolting on a redundant 2D renderer or Box2D, SAGE2 achieves crisp, high-performance 2D/2.5D using **orthographic Reverse-Z Vulkan + Jolt `EAllowedDOFs::Plane2D` + GPU SDF/Textured-Quad batching** — keeping the engine binary small, unified, and 100% Native AOT compatible.

---

## 6. Alignment with Main SAGE2 Roadmap (M9–M11)

This track is **additive and non-blocking** to *Meiro*'s M9–M11 milestones:

- **During M9 (current):** **Gate L0 + L1** can land independently in `sdk/csharp/` and `editor/sagelab/` without touching M9's reactive fog, water, or XPBD cloth work — immediately improving C# scripting ergonomics in external IDEs.
- **At M9 → M10 transition:** **Gate L2 + L3** bring embedded LSP + Save-Build-HotReload into SAGE·Lab just as M10 opens heavy C# gameplay, character, audio, and AI scripting.
- **During M10 → M11:** **Gate L4 + L5** pair naturally with M11's production authoring scale (DDC, prefabs, One-File-Per-Actor, zero-stutter Native AOT export) and [SURREAL_ENGINE_PARITY_PROPOSAL.md](SURREAL_ENGINE_PARITY_PROPOSAL.md) items P2 (Console/CVars), P5 (Character Controller), P12 (In-Game UI), and P15 (`sage2_cli`).

---

## 7. Open Decisions to Confirm Before Implementing Gate L0

1. **Default Roslyn LSP Server Choice:**
   - **`csharp-ls`** — very lightweight `dotnet tool` (MIT), trivial `QProcess` stdio launch, great for quick startup and low RAM.
   - **`Microsoft.CodeAnalysis.LanguageServer`** — official Roslyn server behind VS Code C# Dev Kit (MIT), highest feature completeness (including latest C# 14 & advanced semantic tokens/code fixes), slightly heavier packaging.
   - *Recommendation:* Keep `LspClient` strictly standard LSP 3.17 so either server works behind a configurable command in SAGE·Lab settings, and pin **`csharp-ls`** (or **`Microsoft.CodeAnalysis.LanguageServer`** once RID package hashes are recorded in `sdk/lsp-tool.json`) as the default host tool.
2. **External IDE Priority:**
   - Embedded Qt6 `ScriptEditor` (Gate L3) is meant for fast in-editor tweaks, quick fixes, and teaching/onboarding — not to replace full IDEs. Keeping `.sln`/`.csproj` + `.sage2/project.meta.json` standard guarantees zero lock-in for VS Code, Rider, Neovim, and Visual Studio users.
