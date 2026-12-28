# Basalt Engine Capability Audit & SAGE2 Gap Proposal

**Status:** Proposal (read-only audit and architectural design; no engine or editor code modified).  
**Audited reference:** `reference/basalt-engine/DESIGN.md` and `reference/basalt-engine/Docs/design/01-Architecture.md` through `20-EditorUX.md` at commit `c647a5dedbdf967be381a20b3ff75facea1c068b` (read-only).  
**SAGE2 baseline:** commit `9e4e725` — Milestones M0–M8 complete on macOS arm64, M9 in progress (field bus, reactive fog, air grid, rock relief, bloom, clouds complete; water/ocean & cloth active), M10–M11 and LAB.4–LAB.17 planned ([ROADMAP.md](ROADMAP.md), [SEED.md](../SEED.md), [SURREAL_ENGINE_PARITY_PROPOSAL.md](SURREAL_ENGINE_PARITY_PROPOSAL.md), [SAGELAB_PROJECT_IDE_PROPOSAL.md](SAGELAB_PROJECT_IDE_PROPOSAL.md)).

---

## 1. Executive Summary

`reference/basalt-engine/` is a clean, tightly specified C++20 3D engine designed around **AI-agent end-to-end game authoring** (a standalone `BasaltEditor` driven over localhost JSON-RPC 2.0 and MCP by `basaltctl`), **mechanical test/coverage enforcement**, **single-source component reflection**, and **one-command export with automated smoke verification**.

A full read-only audit of `reference/basalt-engine/DESIGN.md` and its 20 design chapters against SAGE2's implemented codebase and roadmap reveals a sharp, complementary asymmetry:

1. **Where SAGE2 already far surpasses Basalt:**
   - **Rendering & World Scale:** Exclusive Vulkan 1.3+ Sync2 `RenderGraph` (M5), GPU-driven 64-bit Visibility Buffer & 64 KiB Cluster-DAG virtualized geometry with VRAM eviction (M6), toggleable hybrid lighting with DDGI/SSGI/SSR/RT-BVH/SVGF/TAA and a compute path-tracing look-dev oracle (M1/M7), Hillaire physical atmosphere LUTs + GPU SDF/Bézier HUD (M4), 64-bit Large-World Coordinates (LWC) + 3D World Partition + async LZ4 streaming + biome PCG (M8), and unified GPU field bus / reactive fog / air grid / volumetric clouds / ocean (M9). Basalt deliberately cuts ray tracing, TAA, GI beyond SH9/IBL, terrain, particles, skeletal animation, navmesh, streaming, and multiplayer for 1.0 (`01-Architecture.md §1.2`).
   - **Managed Scripting & IDE Workbench:** Dual-mode C#/.NET 10 (CoreCLR collectible ALC hot-reload + Native AOT shipping with zero reflection) + Roslyn SourceGen (`Sage2.Bindings`, `Sage2.SourceGen`, `Sage2.CodeFixes`) + pinned Roslyn LSP (`LAB.1–LAB.3`), plus dynamic LGPLv3 Qt6 Widgets (`editor/sagelab/`) strictly separated from `engine/` by a pure C11 ABI waist (`-fno-exceptions -fno-rtti` private to engine targets).
   - **Offline Provenance:** Pinned unmodified `vendor/` snapshots with zero configure-time downloads (versus Basalt's CMake `FetchContent`).
2. **Where Basalt exposes genuine, high-leverage gaps in SAGE2:**
   - **No Inbound AI-Agent Editor Control Plane or MCP Server (`BG1`):** SAGE2's `editor/sagelab/rpc/json_rpc.{hpp,cpp}` (`LAB.3`) is an *outbound* `QProcess` stdio transport for LSP/DAP sidecars—not an inbound JSON-RPC/MCP server that lets external tools or agents inspect, edit, play-step, screenshot, test, and export a live SAGE·Lab session.
   - **Mechanical Test Discipline & Localized Golden Verification (`BG2`):** SAGE2 has strong per-milestone CTests (`tests/CMakeLists.txt`), but lacks (a) a global test fixture that fails automatically on *any* undeclared `Error`/`Critical`/Vulkan-validation log, (b) a **clustered-tile golden image comparator** (catching localized 8×8 defects that pass whole-frame error averages), (c) **four mechanical coverage gates** (ABI/SDK API, Components, Agent RPC, CTest labels), and (d) `FakeClock` time-injection for watcher/autosave/debounce tests.
   - **Single-Source No-RTTI Component Reflection & Ordered JSON Migrations (`BG3`):** Basalt drives serialization, Inspector UI, scripting fields, RPC schemas, and automated test-value round-trips from one `ComponentRegistry`, paired with ordered, fixture-tested `JsonMigrations` (`VersionTooNew` / `VersionUnsupported` enforcement) and unknown-field preservation (`_unknown`).
   - **Unified Undoable Command Seam, Play-on-Copy Proof & Single-Instance Session Lock (`BG4`):** Routing *both* UI and Agent RPC edits through one undoable command stack with deterministic redo (preserving generated GUIDs), verifying byte-identical Play-on-scene-copy isolation, and adding a PID + executable-verified `.sage2/session.lock` to prevent concurrent SAGE·Lab instances from corrupting `.sage2/assetdb.sqlite` or scenes.
   - **Export Validation Codes, Pre-Export Load Check, Post-Export Smoke Test & Linker-Map Dist Audit (`BG5`):** Folding Basalt's codified `E`/`W` diagnostics, `E008` headless scene-load test, atomic staging, 300-frame headless post-export smoke test, configurable `SigningCommand`, and **pre-strip linker-map symbol audit** (`check_dist_symbols.py`) into SAGE2's `M11.6–M11.8` export pipeline.
   - **Editor UX Governance, Edit-View Exposure Lock & Automated Qt6 UI Regression Harness (`BG6`):** Extending SAGE·Lab's existing `theme.hpp` color tokens and `world_self_test.inl` into full spacing/typography/motion tokens, WCAG contrast unit tests, `UiScale`/`ReduceMotion`, an edit-view **Auto/Locked exposure** toggle with clickable viewport divergence badges, Qt warning-as-test-failure routing, and whole-window `editor.screenshot`.
   - **Sidecar `.meta` Identity & Prefab Override Semantics (`BG7`):** Pairing SAGE·Lab's rebuildable SQLite `AssetDB` with version-controllable sidecar `.meta` files (with deterministic sub-asset GUIDs derived from glTF node paths) and crisp per-field override path grammar for `M11.2` nested prefabs and OFPA.
   - **Runtime Script Fault Isolation, Headless Audio PCM Pull & `--benchmark` Perf Reports (`BG8`):** Per-entity C# script fault isolation + dev watchdog warnings during Play, deterministic PCM-pull `NullAudio` for `M10.4` tests, standardized headless `--benchmark` `PerfReport` JSON, and generated-docs drift tests.
3. **What SAGE2 must NOT adopt:** NVRHI, Clustered Forward+ without a RenderGraph, Lua 5.4 + sol2, Dear ImGui, CMake `FetchContent`, C++ exceptions/RTTI in `engine/`, synchronous-only non-streaming assets, and single-level-only prefabs.

---

## 2. Verified Subsystem & Gap Matrix

Every Basalt reference below was verified directly against `reference/basalt-engine/DESIGN.md` and `Docs/design/*.md`. Every SAGE2 baseline was verified directly against `SEED.md`, `docs/ROADMAP.md`, `editor/sagelab/`, `tools/cli/main.cpp`, `tools/check_*.py`, and `tests/CMakeLists.txt`.

| Area | Basalt (`reference/basalt-engine/`) | SAGE2 Baseline (`9e4e725`) | Classification | Proposal |
| --- | --- | --- | --- | --- |
| **Rendering Architecture** | NVRHI over Vulkan 1.3; Clustered Forward+ (no RenderGraph, no RT, no TAA, no bindless, no terrain/particles; `06-Renderer.md`). | Exclusive Vulkan 1.3+, Sync2 `RenderGraph` (M5), GPU-driven VisBuf + Cluster-DAG (M6), hybrid RT GI/DDGI/SVGF/TAA + path tracer (M1/M7), Hillaire sky (M4), M8 LWC/PCG, M9 field bus/fog/clouds/ocean. | **Surpassed by SAGE2** (Do Not Adopt NVRHI/Forward+) | §3 |
| **AI-Agent Editor RPC, CLI & MCP** | Localhost HTTP JSON-RPC 2.0 (`11-AgentControl.md`): 110 schema-validated commands, Bearer token + `Host`/`Origin` DNS-rebinding defense, `0600` `rpc.json` + stale PID cleanup, 8 ms frame-sliced main-thread dispatcher, continuations, `Busy` locks, atomic `batch` with `$ref`, `basaltctl` CLI, dual-era stdio **MCP** server, auto-generated `AgentCommands.md`, Agent Activity panel + pause toggle. | `editor/sagelab/rpc/json_rpc.{hpp,cpp}` (`LAB.3`) is an **outbound** `QProcess` stdio transport for LSP/DAP only. `tools/cli/main.cpp` (`sage2_cli`) supports only offline `check`, `new`, `meta`, `build`. No inbound agent RPC or MCP server exists or is scheduled in `ROADMAP.md`. | **Net-New Gap** | **BG1** |
| **Test Harness, Golden Diffs & Coverage Gates** | doctest 5-layer suite (`13-Testing.md`): `TestEnvironment` fails on any undeclared Error/Critical/Vulkan log (`PushExpectedError`), **8×8 clustered-tile golden comparator** + `captureSettledFrames`, `FakeClock`, `--order-by=rand`, `check_test_labels.py`, **4 mechanical coverage gates** (Script API, Components, RPC, Goldens), canonical `FeatureTest` project. | Extensive per-milestone CTests (`tests/CMakeLists.txt`), SPIR-V validation, `check_m01_build.py`, `check_m2_player.py`, `world_self_test.inl`. Missing global undeclared-error trap, tile-saturated golden diffing, `FakeClock`, label audit, and mechanical API/Component/RPC coverage gates. | **Net-New + Hardening Gap** | **BG2** |
| **Component Reflection & JSON Migrations** | Single `ComponentRegistry` (`03-CoreSystems.md §3.10`) driving JSON serialization (omit defaults, shortest round-trip floats, `_unknown` preservation), Inspector, scripting, RPC schemas, and `GetTestValues()`. Ordered `JsonMigrations` (`§3.11.2`) rejecting `VersionTooNew` and untested gaps. | Roslyn SourceGen (`LAB.2`) reflects C# script properties; `sage2.project.json` has schema validation (`LAB.1`). Engine ECS components (`EnTT`) have no unified no-RTTI reflection registry or ordered JSON migration framework across scenes/prefabs. | **Net-New + Hardening Gap** (M11.2/M11.4) | **BG3** |
| **Editor Undo, Play-on-Copy & Session Lock** | Every UI and RPC edit goes through `EditorCommand` (`10-Editor.md §10.4`) with deterministic redo (stored UUIDs), `UndoIndex` / `undoTo`, continuous drag merge, and atomic `CompositeCommand`. Play runs on `Scene::Copy` (verified byte-identical). `.basalt/session.lock` checks PID + exe name (`§10.6.2`). Autosave + headless recovery (`§10.6.1`). | SAGE·Lab has `QUndoStack` and Play mode (`editor/sagelab/main.cpp`). `LAB.14` plans play-while-editing + crash-recovery autosave, but does not specify a unified UI+RPC command seam, deterministic redo GUID storage, import-wait barrier, or `.sage2/session.lock` against concurrent editor corruption. | **Hardening Gap** (LAB.14) | **BG4** |
| **Export Validation, Smoke Test & Dist Strip Check** | 11-step async pipeline (`12-Export.md`): codified `E001–E014` / `W001–W006`, **E008 headless load test** of every build scene, `SigningCommand`, atomic staging, **300-frame headless post-export smoke test**, deterministic `.pak` byte-equality test, and **linker-map** Dist symbol check (`Tools/check_dist_symbols.py`, `01-Architecture.md §1.5`). | `M11.6–M11.8` plans `.sage2pak`, platform layouts, CPack installers, SBOM/notices, offline export, and zero SQLite/Qt/CoreCLR linkage (`check_m2_player.py` checks dynamic imports). Missing codified `E`/`W` codes, `E008` pre-export scene load test, post-export headless smoke test before atomic promotion, and pre-strip linker-map audit. | **Hardening Gap** (M11.6–M11.8) | **BG5** |
| **Editor UX System, Exposure Lock & UI Tests** | `20-EditorUX.md`: strict design-token header (colors, spacing, type, radii, motion), WCAG contrast unit test, Lucide icon font + glyph-origin test, `UiScale`/`ReduceMotion`, **edit-view Exposure Lock** + clickable view-divergence badges, ImGui error-as-test-failure routing, `editor.screenshot`, normative UI tests. | `editor/sagelab/theme.hpp` has a solid color token palette; `icons.hpp` draws crisp vector `QPainter` glyphs; `LAB.4` selects Inter + Maple Mono + icon font; `world_self_test.inl` drives widgets via `accessibleName()`. Missing spacing/type/motion tokens, WCAG contrast test, `UiScale`/`ReduceMotion`, edit-view exposure lock + divergence pills, Qt warning-as-failure harness, and generalized UI regression suite. | **Hardening Gap** (LAB.4 / UI) | **BG6** |
| **Asset Provenance (`.meta`), DDC & Prefabs** | Sidecar `<file>.meta` JSON with stable handles + deterministic glTF node-path sub-asset UUIDs (`04-AssetSystem.md`). One runtime blob form shared by DDC and `.pak`. Prefab override path grammar (`Component`, `Component.Field`, `Script.Properties.X`) + apply/revert/unpack (`05-ECS-Scene.md §5.6`). Single-level prefabs only. | SAGE·Lab uses `.sage2/assetdb.sqlite` (editor-only) + flat manifests; `M11.1` plans content-addressed DDC; `M11.2` plans nested prefabs/variants over 128-bit GUIDs + OFPA. Missing version-controllable sidecar `.meta` provenance (making SQLite strictly a rebuildable index) and formal override-path / propagation rules. | **Design Alignment Gap** (M11.1–M11.2) | **BG7** |
| **Scripting Sandbox, Watchdog & Diagnostics** | Lua 5.4 + sol2 (`09-Scripting.md`): sandbox, per-call watchdog budget, soft/hard memory limits, per-entity fault isolation (play continues; hot reload clears fault), `--generate-script-docs` drift test. | C#/.NET 10 CoreCLR hot-reload + Native AOT + Roslyn analyzers (`SAGE2001–SAGE2006`), `LAB.9` `netcoredbg` DAP, `SURREAL_ENGINE_PARITY_PROPOSAL.md` P1/P3 (crash reporter, live REPL). Missing per-entity managed fault isolation / dev tick-budget watchdog during SAGE·Lab Play, plus generated-docs drift tests. | **Partial Gap** (Do Not Adopt Lua) | **BG8** |
| **Physics, Audio & Perf Baselines** | Jolt (`CharacterVirtual`, 16 named collision layers, deterministic sorted contact queue, `07-Physics.md`); `miniaudio` with headless PCM-pull null backend (`08-Audio.md`); `--benchmark <frames>` `PerfReport` JSON (`10-Editor.md §10.1.4`, `13-Testing.md §13.9`). | Jolt `JPH_DOUBLE_PRECISION` rigid bodies exist (M2/M8); `M10.2` plans `CharacterVirtual` + spatial queries; `M10.4` plans spatial audio + `NullAudio` (`SURREAL_ENGINE_PARITY_PROPOSAL.md` P4/P5). Missing explicit PCM-pull headless audio verification in `M10.4` and standardized headless `--benchmark` `PerfReport` schema. | **Hardening Gap** (M10.2/M10.4/CI) | **BG8** |

---

## 3. Architectural Non-Goals (Explicitly Excluded from Adoption)

To uphold [SEED.md](../SEED.md), [AGENTS.md](../AGENTS.md), [ADR 0001](decisions/0001-sage2-architecture.md), and [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md), SAGE2 will **not** adopt the following Basalt choices:

1. **No NVRHI or Multi-API RHI:** SAGE2 stays **Vulkan 1.3+ exclusive** (with MoltenVK on macOS) and keeps its Sync2 `RenderGraph`, bindless descriptors, GPU-driven Visibility Buffer, Cluster-DAG, and RT GI/path-tracer architecture.
2. **No C++ Exceptions or RTTI in `engine/`:** Basalt enables exceptions/RTTI globally because of `sol2` and `nlohmann/json` (`03-CoreSystems.md §3.1.3`). SAGE2 keeps `-fno-exceptions -fno-rtti` (MSVC `/EHs-c- /GR-`) strictly private to `engine/` targets, using `std::expected<T, E>` internally and pure C11 POD tables across the ABI waist. Any JSON/HTTP libraries for agent control live strictly in `editor/sagelab/` and `tools/cli/`, never in `engine/` or `sage2_player`.
3. **No Lua 5.4 / `sol2` Runtime:** SAGE2 keeps **C# 14 / .NET 10** (CoreCLR collectible ALC hot-reload in dev, Native AOT in shipping) with Roslyn SourceGen and Roslyn LSP (`LAB.1–LAB.3`).
4. **No Dear ImGui Editor UI:** SAGE·Lab remains **dynamic LGPLv3 `Qt6::Core`, `Qt6::Gui`, `Qt6::Widgets`** (MPL-2.0, zero `Qt6::Svg`, zero GPLv3 QScintilla).
5. **No Configure-Time Network Downloads (`FetchContent`):** All third-party dependencies remain unmodified, pinned offline snapshots under `vendor/` with recorded provenance and hashes (`vendor/README.md`).
6. **No Downgrade to Basalt's 1.0 Scope Cuts:** Do not regress SAGE2's 64-bit LWC, async streaming, nested prefabs/variants (`M11.2`), OFPA (`M11.2`), 128-bit persistent GUIDs, or co-op architectural seams (`ADR 0002 §6`).
7. **No Editor / RPC / SQLite / Qt Leakage into Shipping Runtime:** The agent control server, importers, SQLite `AssetDB`, and Qt UI live strictly in `editor/sagelab/` and host tools; `sage2_player` never links them.

---

## 4. Detailed Gap Proposals (`BG1`–`BG8`)

### BG1 — AI-Agent Editor Control Plane, `sage2_cli` Control & Native MCP Stdio Server *(Net-New Gap)*

**Basalt reference:** `11-AgentControl.md` (`RpcServer`, `CommandRegistry`, `RpcDispatcher`, `basaltctl`, `basaltctl mcp`, `10-Editor.md §10.1.4.2`, `20-EditorUX.md §20.9.9`).  
**SAGE2 gap:** `editor/sagelab/rpc/json_rpc.{hpp,cpp}` (`LAB.3`) handles *outbound* stdio JSON-RPC to child LSP/DAP servers. SAGE·Lab has no inbound control plane, and `tools/cli/main.cpp` (`sage2_cli`) can only run offline `check`/`new`/`meta`/`build` commands. Neither humans automating workflows nor coding agents can drive a live SAGE·Lab session, step Play deterministically, inspect scenes/logs, capture viewport/editor screenshots, run tests, or export via CLI/MCP.

**SAGE2-native design:**
1. **Editor-Only Localhost HTTP JSON-RPC 2.0 Server (`editor/sagelab/agent_rpc/`):**
   - Strictly inside `sagelab` (never linked by `engine/` or `sage2_player`), started by default on `127.0.0.1` ephemeral port (`--rpc-port <n|auto>`, disabled via `--no-rpc`).
   - **Security contract (matching `11-AgentControl.md §11.2`):**
     - 256-bit cryptographically random Bearer token per session (`Authorization: Bearer <token>`), constant-time comparison; `401` on missing/wrong token.
     - **DNS-rebinding & CSRF defense:** reject any request whose `Host` is not `127.0.0.1:<port>` or `localhost:<port>`, or that carries *any* `Origin` header (`403`).
     - Atomic `0600` (owner-only ACL on Windows) discovery file `.sage2/rpc.json` (`{ Format, Version, Pid, Port, Token, ProjectPath, StartedUtc }`) plus `--rpc-info-file <path>`, with stale PID + zombie-process detection and cleanup on open/shutdown.
     - Request body cap (64 MiB), `404`/`405`/`413`/`415` enforcement, and path confinement (writes restricted to the open project except explicit `--out` screenshot/export/report paths).
2. **Schema-Validated `CommandRegistry` & Frame-Sliced Qt Main-Thread Dispatch:**
   - Every command registers `(Method, Description, Flags[M/U/P/E/R/F/J/A], ParamsSchema, ResultSchema, ExampleParams, Handler)` in a single `CommandRegistry`.
   - Validate JSON Schema on the HTTP worker thread *before* enqueueing onto the Qt main thread, using a closed supported keyword subset checked by a unit test (`CheckSchema`, preventing advertised-but-unenforced constraints).
   - Drain queued requests on SAGE·Lab's frame tick with an **8 ms per-frame CPU budget** so windowed editing stays responsive under agent load.
   - Support **frame-spanning continuations** (`play.step`, `play.runFrames`, `play.waitUntil`, `viewport.captureSequence`, `job.wait`), **exclusive `Busy` locks** (`-32009`) during `TestRun`/`Export` jobs or shutdown, and **atomic `batch`** (`$ref` output substitution `"0.ID"`, full rollback on failure via `CompositeCommand`).
   - Initial command namespaces tailored to SAGE2: `engine.*`, `editor.*`, `project.*`, `scene.*`, `entity.*`, `component.*`, `prefab.*`, `asset.*`, `world.*` (M8/M9 telemetry, biome teleport, field queries), `play.*`, `input.*`, `viewport.*`, `script.*` (Roslyn build/reload/diagnostics), `test.*`, `export.*`, `job.*`, `log.*`, `events.*`, `batch`.
3. **Extend `sage2_cli` (`tools/cli/main.cpp`) & Add Native `sage2_cli mcp`:**
   - Keep `sage2_cli` lightweight (zero engine/Qt/SQLite linkage). Add `start`, `stop`, `status`, `call`, `commands`, schema-driven `<namespace> <verb> --Param value`, `batch`, `logs --follow`, `screenshot`, `test`, `export`, and **`sage2_cli mcp`**.
   - `sage2_cli mcp` serves dual-era MCP over stdio (newline-delimited JSON-RPC 2.0 on stdin/stdout, diagnostics strictly on stderr), auto-exposing every `CommandRegistry` entry as `sage2_<namespace>_<verb>` with `inputSchema`/`outputSchema`, returning inline `image/png` base64 content for `viewport.screenshot` / `editor.screenshot`, and serving live markdown resources (`sage2://docs/commands`, `sage2://docs/abi`, `sage2://docs/agent-guide`).
4. **Auto-Generated Documentation & Agent Activity Dock:**
   - `sagelab --headless --generate-docs <dir>` writes `docs/AGENT_COMMANDS.md` directly from `CommandRegistry`, checked by a drift test against the committed file.
   - Add an **Agent Activity** dock and toolbar status indicator (`bot` glyph, active client tooltip, request/status/JSON log, **Pause Agent** toggle that queues mutating requests without dropping them, and brief hierarchy highlight on agent-touched entities).

**Acceptance gates:**
- Security CTests verify `401` (missing/bad token), `403` (spoofed `Host`, any `Origin`), `0600` permissions, and stale/zombie `rpc.json` recovery.
- Dispatcher CTests verify 8 ms frame-slicing, FIFO ordering, `Busy` during exclusive jobs, atomic `batch` rollback + `$ref`, and `InvalidState` cancellation of pending `play.runFrames` on `play.stop`.
- MCP CTests verify `tools/list` parity with `engine.listCommands`, `tools/call` mutations/errors/screenshots, and `resources/read`.
- End-to-end headless script drives `sage2_cli start` → create/modify scene → build C# script → deterministic Play + screenshot → `sage2_cli stop`, exiting 0.
- `check_m01_build.py` and `check_m2_player.py` confirm zero HTTP/RPC symbols in `sage2_engine` and `sage2_player`.

---

### BG2 — Mechanical Coverage Gates, Undeclared-Error Harness & Clustered-Tile Golden Verification *(Net-New + Hardening Gap)*

**Basalt reference:** `13-Testing.md` (`§13.2` fixtures, `§13.5` goldens, `§13.6` four coverage gates, `§13.7` `check_test_labels.py`, `03-CoreSystems.md §3.2` log ring buffer + error counters).  
**SAGE2 gap:** SAGE2 already enforces strict per-gate CTests (`tests/CMakeLists.txt`), ABI layout checks (`tests/abi_layout.c`), SPIR-V validation, and build-policy scripts. However:
- Individual CTests do not share a process-wide guard that **automatically fails a test on any undeclared `Error`, `Critical`, or Vulkan validation message**.
- Visual/render captures (`tools/check_lookdev.py`, `CPU.0–CPU.1`, `world_self_test.inl`) do not yet standardize a **localized tile-saturation golden comparator**, allowing small localized defects (e.g., an 8×8 hole or missing shadow caster occupying 0.03% of pixels) to pass whole-frame MAE/fraction thresholds.
- There are no **mechanical coverage gates** enforcing that every registered C11 ABI entry, ECS component/field, or Agent RPC command is exercised, nor a label-completeness check ensuring no CTest becomes orphaned from CI label selectors.

**SAGE2-native design:**
1. **Structured Log Ring Buffer & Undeclared-Error Fail Guard:**
   - Add a lightweight, `-fno-exceptions -fno-rtti`-clean log ring buffer (`Sequence`, `Level`, `Tag`, `Message`) and atomic per-tag unexpected-error counters in `engine/src/core/log.{hpp,cpp}`, exposed read-only via `sage2_telemetry_abi.h` (feeding both SAGE·Lab's Console, Agent `log.poll`, and CTests).
   - Route Vulkan validation `ERROR` callbacks through the same `"Vulkan"` error tag.
   - Provide a shared CTest helper (`tests/test_env.hpp`) with `ScopedExpectedError(tag, regex)` that asserts `unexpected_error_count() == 0` at every test exit—making silent warnings-turned-errors or stray validation hazards impossible to miss.
2. **Clustered-Tile Golden Image Comparator (`tools/golden_compare.py` + C++ header):**
   - Implement Basalt's 3-metric gate (`13-Testing.md §13.5.3`):
     1. Whole-image `DifferingFraction` (`d = max(|dR|,|dG|,|dB|) > PixelThreshold`),
     2. Whole-image `MeanAbsError`, and
     3. **Local 8×8 tile saturation cap** (`MaxTileDifferingFraction`, e.g., `0.25` in `strict` software-ICD mode / `0.50` in `loose` native-GPU mode),
     plus automatic red-on-quarter-luma diff PNG output on failure and a `capture_settled_frames(n)` helper for TAA/auto-exposure/streaming convergence.
   - Reuse directly across M1/M6/M7/M9 look-dev tests, `CPU.0–CPU.1` VROOOM worker parity, and SAGE·Lab UI goldens.
3. **Four Mechanical Coverage Gates + Deterministic Test Hygiene:**
   - **C11 ABI / C# SDK Surface Coverage:** track every exported `Sage2*Api` function pointer and generated C# binding in a test-mode audit report (ensuring newly added C11 endpoints cannot ship without at least one test caller).
   - **Component & Reflection Coverage (`FeatureTest` project):** maintain one canonical `tests/projects/FeatureTest/` scene (`AllFeatures.sage2scene`) containing every registered engine component with *non-default* values for every serialized field; fail CI if a component or serialized field is missing or left at default (`13-Testing.md §13.6.2`).
   - **Agent RPC Coverage (`BG1`):** process-wide `Success >= 1` and `Error >= 1` counters per registered command, with an explicit milestone-tagged deferral list whose tests auto-fail once a deferred command starts succeeding (`13-Testing.md §13.6.3`).
   - **CTest Label & Order Hygiene:** add `tools/check_test_labels.py` to fail if any registered CTest lacks a recognized label (`m01..m11`, `lab`, `cpu`, `net`, `unit`, `gpu`, `editor`), run unit suites with randomized order support, and inject a `FakeClock` interface into file watchers, autosave, and debounce timers so timing tests run instantaneously without `sleep`.

**Acceptance gates:**
- A planted stray `Error` log or Vulkan validation error fails a test automatically unless matched by `ScopedExpectedError`.
- A planted 8×8 pixel defect on a 640×360 frame fails `golden_compare` via tile saturation even when whole-frame differing fraction is `< 0.1%`.
- `tools/check_test_labels.py` passes on `tests/CMakeLists.txt` and fails on an unlabeled dummy test.
- Removing a component from `FeatureTest` or skipping an RPC error-path test turns the corresponding coverage gate red with exact missing names.

---

### BG3 — Unified No-RTTI Component Reflection Registry & Ordered JSON Migrations *(Hardening Gap for M11.2 / M11.4)*

**Basalt reference:** `03-CoreSystems.md §3.10–§3.11`, `05-ECS-Scene.md §5.2, §5.5`.  
**SAGE2 gap:** `LAB.2` already uses Roslyn SourceGen to emit zero-reflection metadata for C# scripts (`Sage2Assets`, `Sage2Scenes`, `Sage2PropertyDesc`), and `LAB.1` validates `sage2.project.json`. However, native engine ECS components (`engine/src/scene/`) have no single C++23 `-fno-rtti` descriptor registry driving serialization, SAGE·Lab's Inspector, live inspection (`M11.4`), Agent RPC (`BG1`), and test round-trip generation (`BG2`). Nor is there a unified, step-ordered JSON migration runner across `.sage2scene`, `.sage2prefab`, `.meta`, and project manifests.

**SAGE2-native design:**
1. **Explicit-Registration, Zero-RTTI `ComponentRegistry` (`engine/src/scene/component_registry.{hpp,cpp}`):**
   - Compiled cleanly under `-fno-exceptions -fno-rtti` using explicit `register_engine_components()` (never static-init self-registration, avoiding static-archive TU stripping).
   - Each `ComponentDescriptor` declares `name`, `id`, `flags` (`Required`, `Internal`, `RuntimeOnly`, `HeaderField`), `can_add` precondition hook (e.g., mutual exclusion of `CharacterController` and `RigidBody`), `on_added`/`on_removed`/`on_changed` hooks, and `FieldDescriptor` array (`name`, `type`, `flags`, `min`/`max`/`step`/`units`/`display_name`/`asset_kind`/`enum_names`, byte offset or typed getter/setter function pointers, default pointer, and deterministic `TestValue` metadata).
   - Expose read-only metadata + typed patch apply/read over a pure C11 POD seam (`include/sage2/sage2_reflection_abi.h`) so **five consumers share one source of truth**:
     1. Scene/prefab/OFPA JSON serializer (omits default-valued fields, writes shortest round-trip float literals, preserves unknown components/fields in `_unknown` bags for forward compatibility);
     2. SAGE·Lab Inspector (auto-builds widgets, units, ranges, drag steps, reset-to-default buttons, and asset-kind pickers);
     3. Live entity/property inspection (`M11.4` / `SURREAL_ENGINE_PARITY_PROPOSAL.md` P3) in both CoreCLR and Native AOT;
     4. Agent RPC `component.get`/`set` and JSON Schema generation (`BG1`);
     5. Automated `get_test_values()` round-trip and `FeatureTest` coverage tests (`BG2`).
2. **Atomic Whole-Patch Validation + Lenient Load Recovery:**
   - Interactive/RPC/script writes validate the **entire** patch before mutating anything (returning structured field-path errors on type/enum/range/asset-kind violations, clamping numeric range bounds with a single warning).
   - Scene/prefab file deserialization retries a rejected component patch *one field at a time* so one corrupted field falls back to default with an `Error` log without discarding the rest of the component (`05-ECS-Scene.md §5.5.3`).
3. **Ordered `JsonMigrations` Framework (Editor/Tooling + Shared Parser):**
   - Every JSON document carries `{ "Format": "<Kind>", "Version": <N> }`.
   - Register pure `N -> N+1` JSON-to-JSON migration functions; `upgrade()` walks sequentially to current version, rejecting `VersionTooNew` (newer than engine) and `VersionUnsupported` (missing step) explicitly—never silently ignoring unknown versions.
   - Every migration step requires a before/after fixture test under `tests/fixtures/migrations/`.

**Acceptance gates:**
- Startup self-test asserts enum round-trip, unique field names, no `RuntimeOnly | Serialize` conflict, and valid `TestValue` per field.
- CTests verify `ComponentRegistry` compiles under `-fno-exceptions -fno-rtti`, `get_test_values()` mutates every serialized field with zero clamping, full scene serialize → deserialize → serialize is byte-identical, `_unknown` fields survive round-trip, and `JsonMigrations` upgrades V1→V2→V3 while rejecting V99 (`VersionTooNew`) and missing gaps (`VersionUnsupported`).

---

### BG4 — Unified Undoable Command Layer, Play-on-Scene-Copy & Single-Instance Session Lock *(Hardening Gap for LAB.14)*

**Basalt reference:** `10-Editor.md §10.4` (`EditorCommand`, `UndoStack`), `§10.5` (`PlayState`, `Scene::Copy`), `§10.6` (`AutosaveService`, `SessionLock`).  
**SAGE2 gap:** `editor/sagelab/` already has `QUndoStack` and Play mode, and `LAB.14` schedules play-while-editing and crash-recovery autosave. However, three reliability seams are currently unspecified:
1. Agent RPC mutations (`BG1`) and GUI edits must share one undoable command boundary with deterministic redo (stored 128-bit GUIDs so undo/redo never invalidates downstream references or undo history).
2. Entering Play mode needs a verified deep-copy boundary (plus waiting for in-flight asset imports/cooks) so Play-mode mutations cannot leak into the Edit scene unless the author explicitly uses `LAB.14`'s "keep transform / keep file edit" action.
3. Nothing currently stops two SAGE·Lab processes from opening the same project concurrently and racing on `.sage2/assetdb.sqlite`, `.sage2/project.meta.json`, or scene files.

**SAGE2-native design:**
1. **Unified `LabCommand` (`QUndoCommand` wrapper) for GUI & Agent RPC:**
   - Tag every command with `CommandSource { UI, Rpc, Internal }`, monotonic `uint64_t undo_index` (never reused across `clear()`), and timestamp.
   - **Deterministic Redo:** `CreateEntity`, `DuplicateEntity`, and `InstantiatePrefab` generate their 128-bit GUIDs once on first execution and pass forced GUID lists on redo.
   - **Continuous Merge & Atomic Composite:** gizmo/slider drags (`continuous = true`, within 1,000 ms) merge into one undo entry (including multi-selection `CompositeCommand` drags via `canMergeWith`); RPC edits are never auto-merged; `CompositeCommand` rolls back already-executed children in reverse order on failure.
   - Expose `undoTo(index)` for both Agent RPC (`editor.undoTo`) and SAGE·Lab's History view.
2. **Verified Play-on-Scene-Copy & Import Barrier:**
   - Back Play mode with a deep `Scene::Copy` preserving all 128-bit entity GUIDs (tested byte-identical on serialization), keeping SAGE·Lab's selection intact across Edit ↔ Play transitions.
   - Before entering Play, collect active scene asset dependencies and wait (bounded, cancelable modal in UI / job wait in headless) for any pending import/cook jobs.
   - Compatible with `LAB.14`: file/asset edits propagate live to Play, while runtime entity mutations discard on Stop unless explicitly committed back via a `LabCommand`.
3. **Single-Instance `.sage2/session.lock` & Headless-Aware Autosave Recovery:**
   - On `ProjectSession::open()`, atomically write `.sage2/session.lock` (`{ Pid, StartTimeUtc, Executable }`).
   - If a lock already exists, verify OS liveness **and** executable identity (`proc_pidpath` on macOS, `/proc/<pid>/exe` + non-zombie state on Linux, `OpenProcess` + image name on Windows). If held by a live `sagelab` process, refuse open cleanly (exit code 3 in headless/CLI, inline error in launcher); otherwise treat as stale crash recovery, overwrite the lock, and surface recoverable autosaves (modal in GUI; `RecoverableAutosaves` list + warning in headless/RPC).

**Acceptance gates:**
- CTests cover command execute/undo/redo, failed-command non-push, composite rollback, continuous drag merge vs non-merging RPC commands, `undoTo`, and deterministic redo GUID stability.
- CTest verifies `Scene::Copy` byte-identical serialization and that Play-mode mutations leave the Edit scene untouched on Stop.
- CTests verify `.sage2/session.lock` blocks a live second `sagelab` PID, recovers cleanly from a dead PID or non-editor PID, and deletes the lock on clean shutdown.

---

### BG5 — Export Validation Codes, Headless Pre-Export Scene Load, Post-Export Smoke Test & Linker-Map Dist Audit *(Hardening Gap for M11.6–M11.8)*

**Basalt reference:** `12-Export.md` (`§12.1–§12.7`), `01-Architecture.md §1.5`, `13-Testing.md §13.8.3` (`Tools/check_dist_symbols.py`).  
**SAGE2 gap:** `M11.6–M11.8` in `docs/ROADMAP.md` already specifies `.sage2pak`, platform layouts, CPack installers, SBOM/notices, offline export without Tubular/VM tools, and dynamic-linkage audits (`tools/check_m2_player.py`). Five concrete Basalt safeguards are missing from `M11.6–M11.8`:
1. Codified, stable validation error/warning codes (`E`/`W`) shared by GUI, CLI, and Agent RPC.
2. Pre-export **headless load verification** (`E008`) of every scene included in the build before spending time cooking/packing.
3. **Atomic staging + post-export 300-frame headless smoke test** of the *actual* packaged standalone `sage2_player` + `.sage2pak` before promoting the export directory.
4. **Pre-strip linker-map symbol audit** (dynamic import checks like `otool -L` / `ldd` catch shared libraries, and symbol checks on stripped binaries miss statically linked editor/importer/RPC code—reading the linker map catches static leakage reliably across macOS ld64, Linux GNU ld/lld, and Windows MSVC `/MAP`).
5. Deterministic, byte-identical `.sage2pak` output regardless of asset scan/input order, plus a project-configurable `SigningCommand` hook (keeping secrets in OS keychains/CI env, never in `sage2.project.json`).

**SAGE2-native design (fold directly into `M11.6` and CI):**
1. **Codified Export Diagnostics (`SAGE2_EXPORT_E001..E014`, `W001..W006`):**
   - Machine-readable `{ Code, Severity, Message, AssetPath, ScenePath }` emitted by both `sage2_cli export --validate` and SAGE·Lab's Export dialog (covering missing startup scene, invalid scene/JSON, unresolved asset/script references, failed Native AOT compile, missing platform runtime binary, path/identifier validity, and **`E008`: headless load & dependency resolution failure of any build scene**).
2. **Staged 10-Step Async Export Pipeline with Mandatory Smoke Test:**
   - `Validate (incl. E008)` → `Build Native AOT Scripts` → `Collect Reachable Assets` → `Cook via DDC (M11.1)` → `Write Deterministic .sage2pak` (sorted by 128-bit GUID, xxHash3/CRC per block) → `Write Release Manifest + SBOM/Notices` → `Layout Platform Bundle (.app / Win / Linux)` → `Optional SigningCommand` → **`RunHeadlessSmokeTest`** (launch the *staged* `sage2_player --headless --smoke-test 300`, asserting exit 0, zero error/Vulkan logs, valid pak reads, and non-black output frame when GPU available) → `Atomic Promote Staging -> OutputDir`.
3. **Linker-Map Dist Symbol Audit (`tools/check_dist_symbols.py`):**
   - Configure Release/Dist builds of `sage2_engine` and `sage2_player` to emit a linker map (`-Wl,-map,<file>` on macOS, `-Wl,-Map=<file>` on Linux, `/MAP` on Windows).
   - Run `tools/check_dist_symbols.py` in CI alongside `check_m01_build.py` and `check_m2_player.py`, failing on any non-string-literal symbol matching editor/tool/forbidden prefixes (`Qt6|QWidget|sqlite3|sagelab|AgentRpc|Scintilla|ImGui|httplib|AssetDb|LspClient|DapClient`), while skipping platform string-constant entries (`??_C@` on MSVC, `literal string:` on ld64).

**Acceptance gates:**
- `sage2_cli export --validate` and SAGE·Lab report identical codified `E`/`W` diagnostics for a planted fixture with 6 distinct errors (including a broken build scene caught by `E008`).
- Packing the same assets in shuffled order produces byte-identical `.sage2pak` files.
- A broken startup script or corrupt `.sage2pak` fails the post-export smoke test and leaves the previous output directory untouched (atomic staging).
- `tools/check_dist_symbols.py` passes on real `sage2_engine` + `sage2_player` linker maps and fails on a synthetic map containing an injected editor/SQLite symbol (while passing on harmless string literals).

---

### BG6 — Editor UX Governance, Edit-View Exposure Lock & Automated Qt6 UI Regression Harness *(Hardening Gap on `editor/sagelab/`)*

**Basalt reference:** `20-EditorUX.md` (`§20.2` design tokens, `§20.3` iconography verification, `§20.8.2–§20.8.3` view badges & exposure lock, `§20.11` accessibility/scaling, `§20.13` UI testing & `editor.screenshot`).  
**SAGE2 gap:** SAGE·Lab already has strong foundations: `editor/sagelab/theme.hpp` defines a disciplined graphite color palette (`gutter` through `error`), `editor/sagelab/icons.hpp` renders vector `QPainter` glyphs cleanly without `Qt6::Svg`, `LAB.4` selects Inter + Maple Mono + an icon font, and `editor/sagelab/world_self_test.inl` already proves real Qt widget automation via `accessibleName()` + composited Vulkan readback into `QWidget::grab()`. The gaps exposed by Basalt's `20-EditorUX.md` are:
1. **Incomplete Token Coverage & Drift Prevention:** `theme.hpp` defines colors, but not a centralized 4 px spacing grid, typography scale (`body`/`label`/`small`/`heading`/`mono`), radii, or motion tokens; nothing prevents panel `.cpp` files from hardcoding hex colors or failing WCAG contrast ratios.
2. **Edit-View Auto-Exposure Drift & Missing View-Divergence Badges:** Moving the editor camera re-meters M7's auto-exposure continuously while lighting/material look-dev is underway, and non-default viewport modes (wireframe, debug channels, simulating) lack a unified clickable top-left pill that makes divergence from the shipped game camera unmistakable.
3. **UI Regression Harness & Qt Warning-as-Error:** `world_self_test.inl` is M8-specific; there is no general Qt6 UI test harness that installs a `qInstallMessageHandler` turning Qt layout/warning messages into test failures, tests every dock panel across `FontSize` / `UiScale` ranges, verifies keyboard-only editing, or exposes whole-window `editor.screenshot` to tests and agents.

**SAGE2-native design:**
1. **Expand `editor/sagelab/theme.hpp` to Complete Design Tokens + Contrast Audit:**
   - Add spacing (`space1..space6` on a 4 px grid), derived typography sizes (scaled from `EditorSettings.font_size` and `ui_scale` 75–200%), radii, and `reduce_motion` durations.
   - Add a CTest (`ui.theme-contrast`) verifying every foreground/background token pair clears WCAG AA (`4.5:1` for primary/secondary text, `3.0:1` for disabled text and status indicators), plus a static check flagging literal hex colors outside `theme.{hpp,cpp}`.
   - When `LAB.4` adopts an icon font (e.g., Lucide), include Basalt's glyph-origin test (`20-EditorUX.md §20.3`): verify every named icon resolves to its pinned codepoint in the icon font rather than falling back to Inter's PUA glyphs, and enforce a 1:1 concept-to-icon map.
2. **Edit-View Exposure Lock & Clickable Viewport Divergence Pills:**
   - Add an `Exposure: Auto | Locked` popover (with **Re-meter** and **EV offset** `-5..+5`) in SAGE·Lab's viewport toolbar. `Locked` overrides only the editor viewport's extracted render config (via M7's manual exposure parameter) and never mutates the scene's `PostProcess` component or Play mode.
   - Display subtle top-left pills (`Normals`, `Wireframe`, `Exposure locked`, `Simulating`) whenever the edit viewport differs from the game camera; clicking a pill resets that override.
3. **Generalize `world_self_test.inl` into a Reusable Qt6 UI Suite & `editor.screenshot`:**
   - Extract the composited screenshot helper (`QWidget::grab()` + Vulkan framebuffer readback) into a reusable `EditorScreenshot` utility backing both tests and `BG1`'s `editor.screenshot` RPC/MCP command (supporting optional dock-panel cropping and explicit window size).
   - Install a test-mode `qInstallMessageHandler` routing `QtWarningMsg`/`QtCriticalMsg` (layout overflows, invalid properties, broken stylesheets) into the `BG2` undeclared-error counter so silent Qt UI regressions fail CI.
   - Add normative UI CTests covering: every dock opening cleanly across Edit/Play and `FontSize` 10/15/24, empty states, inline validation errors (rejecting empty entity rename), tooltips naming shortcuts, exposure-lock stability while orbiting, and keyboard-only entity creation → edit → save → play.

**Acceptance gates:**
- `ui.theme-contrast` passes numerically for all `theme.hpp` tokens.
- `ui.exposure-lock` verifies held luminance stays constant while panning sky-to-ground in `Locked` mode and adapts in `Auto`, with the scene's `PostProcess` untouched.
- `ui.panels-clean` opens every SAGE·Lab dock across Edit/Play at 100% and 150% UI scale with zero `QtWarningMsg` / `QtCriticalMsg` emissions and captures a valid `editor.screenshot`.

---

### BG7 — Sidecar `.meta` Asset Provenance & Prefab Override Semantics *(Design Alignment for M11.1–M11.2)*

**Basalt reference:** `04-AssetSystem.md §4.1, §4.4.4`, `05-ECS-Scene.md §5.6`.  
**SAGE2 gap:** SAGE·Lab stores asset metadata in `.sage2/assetdb.sqlite` (git-ignored) and `.sage2/project.meta.json` (regenerated for C# SourceGen in `LAB.2`). Without source-controlled per-asset identity sidecars, moving/renaming an asset in Git/Jujutsu (`LAB.7`) or authoring assets via external tools/agents (`BG1`) risks losing persistent 128-bit GUIDs and sub-asset references on re-import. Similarly, `M11.2` schedules nested prefabs/variants and OFPA, which benefit from adopting Basalt's explicit override-path and propagation contracts up front.

**SAGE2-native design:**
1. **Sidecar `<asset>.meta` JSON Files (Source of Truth) + SQLite `AssetDB` (Rebuildable Index):**
   - Store `{ "Format": "AssetMeta", "Version": 1, "Guid": "<128-bit uuid>", "Type": "...", "ImporterVersion": N, "Settings": {...}, "SubAssets": { "Mesh:<node_path>": "<128-bit uuid>", ... } }` beside every source asset in `Assets/`.
   - Derive sub-asset GUIDs deterministically from `(parent_guid, node_path)` (or record them in `SubAssets`) so re-importing an updated `.glb`/Blender/USD asset preserves scene/prefab overrides (`04-AssetSystem.md §4.4.4`).
   - Treat `.sage2/assetdb.sqlite` strictly as an **editor-local derived index** that can be deleted and rebuilt losslessly from `Assets/**/*.meta` + source files at any time.
   - Adopt Basalt's **single runtime cooked blob per asset type** principle (`04-AssetSystem.md §4.1`) in `M11.1` DDC so editor loading and `.sage2pak` runtime loading exercise the exact same deserializer and C11 ABI path.
2. **Formal Prefab Override Path Grammar & Propagation Rules (Extended for M11.2 Nesting):**
   - Adopt canonical override paths: `"Name"`, `"Active"`, `"<Component>"` (component presence add/remove), `"<Component>.<Field>"`, and `"Script.Properties.<Name>"`, kept sorted and unique on each instance (with instance root `Transform` and `Parent` implicitly overridden).
   - Keep Basalt's exact semantics for **Propagate** (preserve overridden paths, remap internal prefab-local GUIDs, preserve user-added non-instance children), **Apply** (write overrides back to prefab + clear + propagate), **Revert** (per-path or full subtree), and **Unpack**—extended cleanly to chain through nested prefab variants and `M11.2` One-File-Per-Actor files.

**Acceptance gates:**
- Deleting `.sage2/assetdb.sqlite` and reopening a project rebuilds identical 128-bit GUIDs, sub-asset mappings, and `.sage2/project.meta.json` with zero broken scene references.
- Moving a `.glb` together with its `.glb.meta` preserves all scene mesh/material/prefab references; re-importing an edited `.glb` preserves node-level overrides.
- `M11.2` prefab CTests cover per-field override tracking, component presence override, propagation, single-field revert, full apply, unpack, and undo/redo of each.

---

### BG8 — Runtime Script Fault Isolation, Headless Audio PCM Pull, `--benchmark` Reports & Dev Skills *(Targeted Runtime & DX Gaps)*

**Basalt reference:** `08-Audio.md`, `09-Scripting.md §9.3`, `10-Editor.md §10.1.4` (`--benchmark`), `15-AgentsAndSkills.md`.  
**SAGE2 gap:** Four small, high-value operational items that don't fit cleanly into `BG1–BG7` but close the remaining practical gaps:

1. **Managed Script Fault Isolation & Dev Tick Watchdog (Play Mode):**
   - In SAGE2's CoreCLR dev host (`sdk/csharp/Sage2.Host/`), wrap per-entity script lifecycle dispatch (`OnCreate`/`FixedUpdate`/`Update`) so an unhandled managed exception **faults only that entity's script instance** (logging full managed stack trace, incrementing `play.state.ScriptErrors`, surfacing a hierarchy `warning` badge + toast in SAGE·Lab) rather than crashing the editor—while optionally breaking when `SURREAL_ENGINE_PARITY_PROPOSAL.md` P3's break-on-error mode or `LAB.9` DAP debugger is attached. Clearing/hot-reloading the script un-faults the instance.
   - Add a configurable dev-mode per-tick execution-time warning threshold (default e.g. 50 ms warn, optional cancel/fault token) to catch runaway loops during interactive editing without violating Native AOT constraints.
2. **Deterministic PCM-Pull `NullAudio` Backend (Fold into `M10.4`):**
   - `SURREAL_ENGINE_PARITY_PROPOSAL.md` P4 and `ROADMAP.md` `M10.4`/`M10.6` already require `NullAudio`. Specify Basalt's key testing upgrade (`08-Audio.md §8.1`): in headless/`NullAudio` mode, `audio_step(dt)` pulls `round(dt * 48000)` mixed stereo PCM frames into a bounded scratch buffer readable via a test hook, allowing headless CTests to assert actual RMS/peak loudness, 3D distance attenuation, stereo panning, voice stealing, and crossfade envelopes with zero audio hardware.
3. **Standardized Headless `--benchmark <frames>` `PerfReport` JSON:**
   - Add `--benchmark <frames> [--benchmark-report <path>]` to `sage2_player` and `sagelab --headless` (120 warm-up frames + N measured uncapped deterministic frames, reading M5's `Sage2TelemetryApi` CPU/GPU pass timers) emitting a versioned `PerfReport` JSON (`CpuFrameMs.{Mean,P95,P99}`, `GpuFrameMs.{Mean,P95}`, `GpuPassMs[]`, draw calls, VRAM, managed heap, script errors) plus a `tools/compare_perf.py` regression checker.
4. **Repository Development Skills & Generated-Reference Drift Gates:**
   - Complement [AGENTS.md](../AGENTS.md) with concise, versioned repo skills for engine contributors and game-building agents (`add-c11-abi`, `add-component`, `add-rpc-command`, `drive-sagelab`, `renderer-change`) and a CI drift test verifying generated API/RPC reference markdown files match the compiled registries line for line (`13-Testing.md §13.3`, `Editor: the committed references are the ones the registry renders`).

**Acceptance gates:**
- A throwing C# script in Play mode faults only its entity, increments `ScriptErrors`, keeps SAGE·Lab responsive, and recovers cleanly after hot reload.
- `M10.4` headless audio CTest verifies non-zero RMS on active voice, stereo pan energy shift left vs right, distance rolloff attenuation, and silent output after stop—with no OS audio device.
- `--benchmark 120` writes a schema-valid `PerfReport` JSON with nearest-rank `P95`/`P99` and zero NaN/negative timings.

---

## 5. Recommended Phased Adoption Plan

To avoid disrupting M9's critical path (water/ocean and XPBD cloth), adopt `BG1–BG8` in four incremental phases aligned with SAGE2's existing tracks:

| Phase | Target Track | Proposals | Concrete Deliverables & Why Here |
| --- | --- | --- | --- |
| **Phase 1: Test, UX & Safety Hygiene** | Parallel to **M9 / LAB.4** *(zero engine risk)* | **BG2** (core), **BG4** (lock), **BG5** (linker map), **BG6** (tokens/exposure/warnings) | Structured log ring buffer + undeclared-error fail guard; `tools/golden_compare.py` (8×8 tile saturation); `tools/check_test_labels.py`; `tools/check_dist_symbols.py` on linker maps; `.sage2/session.lock`; `theme.hpp` full tokens + WCAG contrast test; edit-view Exposure Lock + view badges; Qt warning-as-failure test handler. |
| **Phase 2: Agent Control Plane & Runtime Safety** | With **LAB.4–LAB.5 / M10** | **BG1**, **BG8** | `editor/sagelab/agent_rpc/` (secure localhost HTTP JSON-RPC 2.0 + `CommandRegistry` + 8 ms frame-sliced dispatcher + atomic `batch` + Agent Activity dock); `sage2_cli` control + **`sage2_cli mcp`**; RPC coverage gate + `docs/AGENT_COMMANDS.md` drift test; C# entity fault isolation; `NullAudio` PCM-pull in `M10.4`; `--benchmark` `PerfReport`. |
| **Phase 3: Unified Reflection, `.meta` & Prefab Semantics** | With **M11.1–M11.4 / LAB.14** | **BG3**, **BG7**, **BG4** (undo/copy) | No-RTTI `ComponentRegistry` + `sage2_reflection_abi.h` + `JsonMigrations`; `FeatureTest` component coverage gate; sidecar `.meta` files + rebuildable SQLite `AssetDB`; prefab override path grammar & propagation for M11.2 nested prefabs/OFPA; unified GUI+RPC `LabCommand` undo with deterministic redo GUIDs + verified Play-on-scene-copy. |
| **Phase 4: Shipping Export Hardening** | With **M11.6–M11.8** | **BG5** (full pipeline) | Codified `E001–E014` / `W001–W006` export diagnostics; `E008` headless scene-load validation; deterministic `.sage2pak` byte-equality test; `SigningCommand` hook; atomic staging + 300-frame headless post-export smoke test of the real standalone Native AOT `sage2_player`. |

---

## 6. Verification Checklist (Before Promoting Any Phase)

Per [AGENTS.md](../AGENTS.md), none of `BG1–BG8` are marked complete until recorded evidence exists on real builds:

1. **Boundary & ABI preservation:** `m01.build-policy` (`check_m01_build.py`), `m2.player-policy` (`check_m2_player.py`), and `check_dist_symbols.py` confirm `-fno-exceptions -fno-rtti` stays private to `engine/`, zero C++ symbol leakage across the C11 ABI, and zero Qt/SQLite/CoreCLR/RPC/HTTP linkage in `sage2_player`.
2. **Offline reproducibility:** Zero new configure-time network downloads; any new third-party library (e.g., an HTTP server helper in `editor/sagelab/agent_rpc/` if not built on Qt/POSIX sockets) is vendored as an unmodified pinned snapshot with provenance in `vendor/README.md`.
3. **Zero silent regressions:** All new CTests run under the undeclared-error guard with zero Vulkan validation errors and pass `tools/check_test_labels.py`.
