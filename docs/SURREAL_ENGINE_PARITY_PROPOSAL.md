# SurrealEngine Capability Audit & SAGE2 Feature-Parity Proposal

**Status:** Proposal (audit and architectural design; no engine code modified).  
**Audited reference:** `reference/SurrealEngine/` at commit `cb701459e6d15b307b53a5aecf01f3313ae59da0` (2026-12-21).  
**SAGE2 baseline:** commit `2ab3fc4` — Milestones M0–M8 complete on macOS arm64, M9 Field Bus complete, M9 Reactive Fog / Water / XPBD Cloth in progress, M10–M11 planned ([ROADMAP.md](ROADMAP.md), [ADR 0001](decisions/0001-sage2-architecture.md), [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md)).

---

## 1. Executive Summary

`reference/SurrealEngine/` is a clean-room C++ reimplementation of **Unreal Engine 1** targeting Unreal (v200–227k), Unreal Tournament 99 (v400–469e), Deus Ex, Klingon Honor Guard, and sibling UE1 titles. A full source-level audit (~225k LOC across `SurrealEngine/`, `SurrealGPU/`, `SurrealVideo/`, `SurrealWidgets/`, and `Tools/Zipdir/`) shows a clear asymmetry between the two engines:

1. **Where SAGE2 already surpasses SurrealEngine:** Modern Vulkan 1.3+ GPU-driven Visibility Buffer and 64 KiB Cluster-DAG virtualized geometry with VRAM eviction (M6), toggleable hybrid lighting with DDGI/SSGI/SSR/RT-BVH/SVGF and a path-tracer look-dev oracle (M1/M7), Hillaire physical atmosphere LUTs (M4), 64-bit Large-World Coordinates + 3D World Partition + async LZ4 streaming + biome PCG (M8), unified GPU wind/wetness field bus (M9), Jolt full rigid-body physics (M2/M8), Chase-Lev work-stealing `JobSystem` + Sync2 `RenderGraph` + hardware GPU timestamp profiler (M5), ReShade FX post-processing, dual-mode C#/.NET 10 CoreCLR hot-reload & Native AOT scripting (M0.2/M2), and a working Qt6 SAGE·Lab editor with BVH ray-picking, 3D gizmos, undo, telemetry, and Blender DCC import (M3–M8).
2. **Where SurrealEngine has real, verified capabilities that SAGE2 currently lacks (or only partially plans):**
   - **Recursive portals, mirrors, and 3D skyboxes** (stencil + clip-plane sub-frames with portal-warped actor transforms).
   - **Offscreen render-to-texture (`ScriptedTexture` / PiP viewports), animated procedural textures, world billboards, and occlusion-tested coronas.**
   - **Native HDR swapchain output (linear scRGB / HDR10) with display calibration.**
   - **Multi-backend spatial audio with deterministic headless `NullAudio`, WAV loop points, tracker/subsection music, and real-time FFT speech lip-sync.**
   - **Kinematic character controller modes** (Walking with step-up/ledge guard, Swimming with buoyancy/exit step, Flying, Ladders, Moving-Platform carrier inheritance + encroachment), **body/foot/head spatial zones**, **spline camera/actor cutscene rails** (interpolating FOV, time dilation, and screen flash), and **level-travel + save-state transfer**.
   - **Actor/script ergonomics:** built-in timers, `LifeSpan`, `Touch`/`UnTouch`, state-machine/latent coroutine actions (`Sleep`, `MoveTo`, `FinishAnim`, `FinishInterpolation`), and a **unified reflection console (`get`/`set`/`exec`)** with `|`-chained input action/axis aliases and non-destructive user-config layering.
   - **Live interactive script debugging & out-of-process crash reporting** (breakpoints, break-on-error, callstack frames, regex actor inspection, tracepoints, dual native+script stack dumps packaged into `.zip` crash reports).
   - **Retained in-game UI widget toolkit + `.int` localization** (menu/dialog/terminal hierarchy, word wrap, hotkeys, DPI scaling) and **in-engine video playback** with A/V clock sync.
   - **Headless commandlet CLI pipeline** (export, compile, collision regression tests, codegen) and **4-pane orthographic wireframe viewports** in the editor.
3. **Where SurrealEngine is stubbed or incompatible with SAGE2's architecture:** SurrealEngine's editor (`SurrealEditor`) is a read-only map viewer with all editing/browser menus stubbed; its skeletal skinning, static meshes, progressive mesh LOD collapsing, EFX/reverb audio, networking (`TcpLink`/`UdpLink`/`WebRequest`), UnrealScript bytecode emitter, garbage collector (`GC::Collect()` commented out), and most procedural water/ice/fire spark types are incomplete or stubbed. Its multi-API RHI (D3D11/OpenGL), custom `SurrealWidgets` toolkit, exception-heavy C++, and UE1 package/BSP architecture conflict with SAGE2's non-negotiable contracts and should **not** be replicated.

This document records the verified subsystem audit (§2), defines explicit architectural non-goals (§3), and proposes a **15-item, evidence-gated feature-parity plan (§4–§5)** mapped cleanly onto SAGE2's C11 ABI, C++23 (`-fno-exceptions -fno-rtti`), Vulkan 1.3+, Jolt, EnTT, C#/.NET 10 Native AOT, Qt6 SAGE·Lab, and M9–M11 roadmap.

---

## 2. Verified Capability Audit of `reference/SurrealEngine/`

Every entry below was verified directly against `reference/SurrealEngine/` source files (not solely from `Docs/Status.md`).

### 2.1 Rendering, Visibility, Portals & Post-Processing

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Scene Visibility & Occlusion** | Front-to-back BSP traversal + 2048×1080 SSE2 scanline `BspClipper` (`Render/VisibleFrame.cpp`, `BspClipper.cpp`). | `ViewZoneMask` PVS culling commented out; translucent sort is inverted (`a.DistSqr < b.DistSqr` in `VisibleFrame.cpp:312`). | **Surpassed (M6):** Two-pass GPU Reverse-Z Hi-Z culling + 64-bit Visibility Buffer. |
| **Portals, Mirrors & 3D Skyboxes** | Up to depth 4 recursive sub-frames using stencil inc/depth-clear/dec + `gl_ClipDistance[1]` (`Render/VisiblePortal.cpp`, `VisibleFrame.cpp`): `USkyZoneInfo`, `UWarpZoneInfo`, `PF_Mirrored`. | Mirrors disabled at `PortalDepth > 0`; traces do not pass through portals; coplanar mirror merge disabled. | **Gap:** Not implemented or currently on M9–M11 roadmap. |
| **Render Backends & GPU Layer** | Native Vulkan (`RenderDevice/Vulkan/` + `SurrealGPU` with volk, VMA, embedded glslang, 16,536 bindless textures, 50+ formats), D3D11 (`RenderDevice/D3D11/`), OpenGL (`RenderDevice/OpenGL/`). | Vulkan stalls every frame (`vkWaitForFences` per submit); D3D11/GL only support 7 texture formats; GL readback/hit-test is `#if 0`; `SurrealGPU`'s high-level WebGPU-like `GPU*` API is unused/stubbed. | **Surpassed (M0.3/M5):** Vulkan 1.3+ exclusive, Dynamic Rendering, Sync2 `RenderGraph`, multi-frame pipelining, Slang, async transfer. |
| **Blend Modes, Decals, Sprites, Coronas** | 33 scene + 33 tile pipelines covering translucent/modulated/highlighted/masked/invisible/subpixel-font (`RenderPassManager.cpp`); per-node decals (`VisibleDecal.cpp`); camera billboards & anim-once sprites (`VisibleSprite.cpp`); raycast-occluded additive coronas (`VisibleCorona.cpp`). | `VisibleBrush` draws mover polys twice (`pass = 0, 1` unused). | **Partial:** M6 has clustered PBR decals; lacks built-in billboard sprites and raycast/depth-occluded lens coronas. |
| **HDR, Bloom & Display Output** | `RGBA16F` + MSAA (1×/2×/4×), 4-mip separable Gaussian bloom (`SceneTextures.cpp`), 16 present permutations (2 gamma modes, contrast/saturation/brightness, 8×8 Bayer dither), **native linear scRGB HDR swapchain** (`VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT` / `R16G16B16A16_FLOAT`). | `Scene.frag` clamps each draw to `[0, 1]`, so bloom only fires on additive overbright. | **Mostly Surpassed, 1 Gap:** M1/M7 have ACEScg, AgX/ACES, bloom, auto-exposure, TAA, IGN dither, ReShade FX — but **no native HDR10/scRGB swapchain output**. |

### 2.2 Lighting, Shadows & Volumetric Fog

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Static/Dynamic Lighting & Shadows** | Float `RGBA32_F` lightmaps with static/dynamic split caching, 3×3 Gaussian blur over UE1 1-bit static `LightBits`, per-frame light BVH (`Light/LightActorTree.cpp`), 9 `LightType` waveforms (pulse/blink/strobe/flicker/palette), 10 `LightEffect` functions (SSE2/NEON `LE_None`, spot, cylinder, shell, wave, searchlight), 8-light per-actor 3-point raycast visibility (`LightSystem.cpp`). | 7 animated effects (`TorchWaver`, `FireWaver`, `Shock`, `Disco`, etc.) aliased to `SlowWaveEffect`; dynamic lights cast **no shadows** on BSP/movers. | **Surpassed (M7):** 16×9×24 clustered lights (256+), CSM, GTAO/SSGI/SSR/DDGI, RT-BVH soft shadows/reflections/GI + SVGF. *(Note: procedural light animation curves like flicker/pulse/strobe/searchlight are useful gameplay/look-dev presets to expose.)* |
| **Volumetric Fog** | Analytical Inigo Quilez sphere fog into per-surface `RGBA32_F` fogmaps + up to 4 per-vertex fog balls (`Light/FogmapBuilder.cpp`, `LightSystem_Fog.cpp`). | Compile-time disabled in debug builds (`#define NOFOG`). | **Surpassed (M1/M4/M9):** Hillaire aerial LUTs + M9 temporal froxel volumetric fog & Eulerian velocity advection. |

### 2.3 Meshes, Animation & Procedural/Dynamic Textures

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Vertex / LOD / Skeletal / Static Meshes** | `UMesh` & `ULodMesh` vertex frame interpolation, tweening, Deus Ex 4-channel additive blend layers (`VisibleMesh.cpp`), `Fatness` normal extrusion, sphere env-mapping, `SpecialFaces` weapon attachment sockets. | **`USkeletalMesh` skinning is NOT implemented** (`DrawSkeletalMesh` calls `DrawMesh`); **`UStaticMesh` is completely stubbed**; `ULodMesh` never collapses vertices at runtime. | **Surpassed for static/LOD (M6); Planned for skinned (M10):** Cluster-DAG continuous LOD + M10 GPU skeletal skinning, IK, Motion Matching, morph targets. |
| **Procedural & Scripted Textures** | `UTexture` mip + S3TC + animated texture chains; `UScriptedTexture` offscreen CPU `P8` canvas (`DrawTile`, `DrawText`, UnrealScript `RenderTexture` callback); `UFireTexture` 4-tap cellular automaton + 13/29 spark emitters; `UWaterTexture` wave PDE. | 16/29 fire sparks fall back to `Sparkle`; 18/20 water drops stubbed; `UWaveTexture` is a hardcoded waterfall hack; `UWetTexture` is X-only; `UIceTexture` is a passthrough copy; `ReplaceTexture` stubbed. | **Gap:** No offscreen render-to-texture (`ScriptedTexture` / PiP monitor) or GPU procedural texture graph/surface generator. |

### 2.4 Audio & Music

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Audio Backends** | 3 switchable backends (`Audio/AudioDevice.cpp`): OpenAL Soft (3D spatialization, linear clamped rolloff, dedicated 16-buffer music thread), custom `AudioMixer` + WASAPI/ALSA (peak limiter, r8brain resampling), and wall-clock-tracked **`NullAudioDevice`** (32 virtual channels). | No EFX/reverb, no underwater LPF, no occlusion (INI properties only); OpenAL `AL_ORIENTATION` swaps forward/up, `RemoveSound` has an infinite-loop bug, source velocity/Doppler unused; `AudioPlayer` unavailable on macOS. | **Planned (M10 §2):** M10 plans streaming QOA/Opus, 3D spatialization/Doppler, Jolt raycast occlusion, FDN reverb, DSP buses, adaptive stems — **needs explicit headless `NullAudio` + WAV loop points**. |
| **Codecs, Tracker Music & Lip-Sync** | WAV (`dr_wav`, including `smpl` loop points), FLAC (`dr_flac`), MP3/MP2 (`minimp3_ex`), OGG (`stb_vorbis`), **OpenMPT tracker modules (`.umx`/IT/XM/S3M/MOD) with runtime subsong switching** (`AudioSource.cpp`), and **KissFFT real-time speech-to-phoneme lip-sync** (`USound.cpp`, 10 Hz `E/M/U/O/A/F/T/X`). | Music transitions cut abruptly (crossfade `TODO`); `OggAudioSource` seek only supports 0; `RMusicPlayer` has 7 stubbed natives. | **Gap (fold into M10):** Tracker/subsection music support and FFT audio-to-phoneme lip-sync are not yet specified in M10. |

### 2.5 Collision, Physics & Kinematic Gameplay Movement

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Collision Queries** | Double-precision BSP ray (`TraceRayModel`), swept AABB against BSP `LeafHulls` with dynamic axial bevel planes (`TraceAABBModel`), 256-UU 3D spatial hash grid (`CollisionSystem`), swept cylinder-cylinder, ray-sphere/cylinder/disc, local-space transformed `UMover` traces. | `EncroachingActors` and `SphereCapsuleOverlap` have logic bugs (`OverlapTest.cpp`); non-mover brush actors ignored; spatial grid silently fails over 100 buckets; `TraceActorsIterator` / `ParabolicTrace` bugs. | **Surpassed for general physics (M2/M8):** Jolt v5.7.0 (`JPH_DOUBLE_PRECISION`) + SAH BVH picking; **lacks high-level C11 spatial-query sweep/overlap APIs exposed to C#** (raycast, swept capsule/box/sphere, overlap, mover encroachment). |
| **Character & Kinematic Physics** | 50 Hz max substep (`UActor.cpp`); 9 working modes: `PHYS_Walking` (step-up, slope slide, ledge guard + `MayFall`, Deus Ex ladders), `Falling` (air control, bounce, landing), `Swimming` (buoyancy, currents, water-exit step-up), `Flying`, `Projectile`, `Rolling`, `Rotating`, `MovingBrush` (8-keyframe smoothstep carrier inheriting translation + yaw to `BasedActors`), `Trailer`. | `PHYS_Spider` empty; `PHYS_Flying` zeroes `Velocity.z` every tick; `PHYS_Projectile` misses movers on `HitWall`; `SetRotation` skips encroachment/re-indexing; roll rotation unimplemented. | **Gap:** Jolt rigid bodies exist (M2), but **no kinematic character controller** (walking/step-up/ledge/swim/climb/moving-platform carrier) is built or exposed over C11 yet. |
| **Spatial Zones & Cutscene Splines** | BSP `PointRegion` separating body/foot/head zones (`ZoneChange`, `FootZoneChange`, `HeadZoneChange`) driving gravity, friction, currents, pain/drowning timers (`UActor_Zone.cpp`, `UPawn_Zone.cpp`); `PHYS_Interpolating` along `UInterpolationPoint` chains driving pose, FOV, time dilation, and screen flash. | Underwater collisions buggy in some games (`Docs/Status.md`). | **Partial:** M4 has RMF splines and M9 has field clipmaps, but **no spatial physics/environment volume API** and **no spline cutscene/camera-rail runner**. |

### 2.6 Scripting, Reflection, State Machines, Saves & Config

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Scripting Runtime & Reflection** | Load-time bytecode-to-AST lifting + iterative stack-machine VM (`VM/Frame.cpp`), 1,103 native bindings via typed templates (`RegisterVMNativeFunc_0..15`), runtime `PropertyDataBlock` layout, 64-bit `ProbeMask` events, **actor state machines (`GotoState`/`BeginState`/`EndState`)**, **10 latent coroutine actions** (`Sleep`, `MoveTo`, `FinishAnim`, etc.), 14 actor/world iterators (`VM/Iterator.cpp`). | `Compiler/` only lexes/parses/builds debug line info (semantic analysis `#if 0`, no bytecode emitter); `GC::Collect()` commented out in `UnloadMap()`; `PropertyDataBlock::Reset()` destructors disabled; dynamic arrays incomplete; no net replication. | **Surpassed on runtime/safety (M0.2/M2):** C#/.NET 10 (CoreCLR hot-reload + Native AOT) + Roslyn SourceGen (zero reflection, zero GC leaks). **Ergonomic gap:** No AOT-safe entity state-machine / latent coroutine framework, actor timers, or `LifeSpan` / `Touch` event helpers. |
| **Save/Load, Level Travel & Config/L10n** | Atomic `.tmp -> .old` save serialization (`PackageWriter.cpp`, `SaveGameToSlot`), transitive `ObjectTravelInfo` inventory/property transfer across levels (`ObjectTravelInfo.cpp`), `UnrealURL` (`map#portal?opt=val`), line-preserving non-destructive `SE-*.ini` overlay config (`IniFile.cpp`), `.int` / `SystemLocalized/<lang>` localization (`PackageManager.cpp`). | `savegame` console command commented out; hub travel `TODO`; non-object array travel broken; `UStaticMesh`/map/fixed-array save incomplete; `PackageRemap` unused. | **Planned/Gap (M11):** M11 plans atomic saves; **level-travel manifests, URL routing, non-destructive user config overlays, and localization tables** are not yet specified. |
| **Narrative / Flag Systems** | Deus Ex `UConversation` event graphs (`Packages/ConSys/`) and typed persistent `UFlagBase` (`Packages/Extension/UFlagBase.cpp`). | Some ConSys classes omit `Save()`. | **Optional SDK layer:** Better served as an optional C# gameplay package over M11 saves. |

### 2.7 AI, Navigation & Perception

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **Navigation & Reachability** | Pre-baked `ReachSpec` waypoint graphs (`RouteCache[16]`), `FindPathTo`/`FindPathToward`/`FindBestInventoryPath`, `SpecialHandling` hooks for doors/lifts, runtime dry-run reachability (`ReachableWalking`/`Swimming`/`Flying`, up to 32 steps + ledge-drop check). | Uses unweighted BFS (no A*/Dijkstra priority queue); ignores `ReachSpec::reachFlags` and `ExtraCost`/`SpecialCost`; `UPawn::Tick` has `MoveTimer -= max(...)` bug cutting latent moves short; `UPak` `PathNodeIterator` stubbed. | **Planned (M10 §4):** M10 plans tiled navmesh + 3D volumetric nav + 1,000+ crowd LOD — should explicitly include **off-mesh `SpecialHandling` links** and **reachability probes**. |
| **Perception & Targeting** | 3-point LOS (`LineOfSightTo`), vision cone (`CanSee`), staggered `SightCounter` (`SeePlayer`/`EnemyNotVisible`), 2-slot deduplicated noise (`MakeNoise`/`CanHearNoise`/`HearNoise`), team-aware `PickTarget`, Deus Ex alliance hostility matrix. | Deus Ex `AISendEvent`/`AIVisibility`/`AICanSmell` etc. stubbed. | **Planned (M10 §4):** Specify sight-cone + multi-point LOS, acoustic noise propagation, and faction hostility cleanly in M10. |

### 2.8 In-Game UI, Video, Editor, Debugger, Console & Tooling

| Capability | Verified in SurrealEngine | Caveats / Gaps in SurrealEngine | SAGE2 Baseline |
| --- | --- | --- | --- |
| **In-Game UI & HUD** | 2D `UCanvas` (`DrawTile`, word-wrapped/hotkey `DrawText`, `DrawActor`, `DrawViewport` PiP, CRT/UI scaling) + 22 Deus Ex `UWindow`/`UGC` widget classes (`RootWindow`, `Modal`, `List`, `Edit`, `Button`, `Scroll`, `ComputerWindow`, etc.). | ~60 `LogUnimplemented` calls remain across `Extension/Windows/`. | **Partial (M4):** M4 `Sage2OverlayApi` provides GPU 2D SDF shapes + 3× supersampled TrueType Bézier text, but **no retained in-game widget/layout/focus system** (menus, dialogs, lists, text input). |
| **Video Playback** | Embedded `SurrealVideo` (minimal LGPL FFmpeg extract) + RIFF/AVI reader decoding Indeo 5 + MS ADPCM (`Video/VideoPlayer.cpp`) with audio-clock sync and multi-layer mask compositing (`Engine::PlayVideo`). | Hardcodes Indeo 5 + MS ADPCM; eagerly buffers full file in RAM; no modern codecs. | **Gap:** No video/cutscene playback subsystem. |
| **Editor & Viewports** | `SurrealEditor`: 4-pane fixed layout (`Top`, `Front`, `3D`, `Side`) with color-coded 2D orthographic wireframes and 3D fly camera (`UI/Editor/`). | **Read-only level viewer:** File New/Save, Edit Undo/Redo/Delete, all View browsers, CSG/BSP builders, selection, gizmos, and inspector are empty stubs. | **Surpassed (M0.3–M8):** SAGE·Lab has Outliner, Inspector, Asset DB, Telemetry, ReShade FX, World Map, BVH picking, 3D gizmos, `QUndoStack`, Blender import. **Small gap:** 4-pane / orthographic wireframe viewport modes. |
| **Live Script Debugger** | `SurrealDebugger` terminal REPL (`DebuggerApp.cpp`, 23 VM commandlets): `step`/`next`/`finish`/`continue`, expression breakpoints, `break error`, callstack frames + syntax-highlighted source listing, `locals`, regex-filtered live actor/property `print`, bytecode/AST disassembly, and function call `trace` points. | Watchpoints stubbed; trace delete/enable/disable shadowed by breakpoint commandlet names; no arrow-key history. | **Gap:** No in-engine script/entity REPL debugger, live call-trace hooks, or break-on-error diagnostic inspector. |
| **Console / Exec & Input Aliases** | Unified `ConsoleCommand` (`Engine.cpp`): `get`/`set` reflection on subsystems/classes, `stat render|audio`, `setres`/`togglefullscreen`, `open`/`switchlevel`, `keybinding`/`set input`, `|`-piped subcommands, `button`/`axis` aliases, automatic UnrealScript `exec` dispatch. | `savegame`, `showlog`, `playsong`/`stopsong`, `SaveTimeDemo` stubbed/commented. | **Gap:** No runtime developer console (`get`/`set`/`exec`), CVar registry, or user-rebindable action/axis alias system. |
| **Crash Reporter & Diagnostics** | Out-of-process crash viewer (`--showcrashreport`), Win32 SEH minidump + `DbgHelp` symbolication, macOS `sigaltstack` + `.ips` JSON parser, dual native+script stack capture, JSON log persistence, one-click `.zip` crash bundle export (`Utils/CrashReporter.cpp`, `ErrorWindow.cpp`). | Linux and MinGW/Clang-Windows backends are empty stubs; Editor does not register crash reporter. | **Gap:** SAGE2 has `VK_EXT_device_fault` and Chrome Trace profiler (M5), but **no cross-platform crash handler or diagnostic bundle exporter**. |
| **CLI Commandlets, Packaging & Launcher** | Interactive commandlets (`native extract/update`, `export scripts/textures`, `compile`, `collision`), `Tools/Zipdir` `.pk3` asset packer, SHA-1 multi-game launcher (`UE1GameDatabase`, `LauncherWindow`, `Settings.json`). | `export all/sounds/music/meshes/level` stubbed; commandlets require interactive debugger host rather than headless CLI exit codes. | **Partial:** SAGE2 has `sage2_cooker` and flat manifests (M2/M8), but **no unified headless `sage2_cli` commandlet runner** or multi-profile launcher/archive tool. |

---

## 3. Architectural Non-Goals (Explicitly Excluded from Parity)

To preserve [SEED.md](../SEED.md), [ADR 0001](decisions/0001-sage2-architecture.md), and [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md), SAGE2 will **not** adopt the following SurrealEngine designs:

1. **No Multi-API RHI (D3D11 / OpenGL / D3D12):** SAGE2 stays **Vulkan 1.3+ exclusive** (with MoltenVK on macOS). No backend vtable tax or divergent format tables.
2. **No UE1 Binary Package / BSP-Only World / UnrealScript VM:** SAGE2 keeps `entt::basic_registry<std::uint64_t>`, generational `AssetPool<T>`, Cluster-DAG 64 KiB pages, and **C#/.NET 10** (CoreCLR hot-reload + Native AOT) with Roslyn SourceGen — never a custom bytecode VM or tracing GC in C++.
3. **No Custom Desktop Widget Toolkit (`SurrealWidgets`):** SAGE·Lab remains **dynamically linked Qt6 Core/Gui/Widgets (LGPLv3-clean, MPL-2.0)** behind the C11 ABI. In-game UI builds on M4's GPU SDF/Bézier `Sage2OverlayApi` rather than duplicating a software-rasterized desktop widget library.
4. **No C++ Exceptions or RTTI in `engine/`:** All proposed engine subsystems compile privately under `-fno-exceptions -fno-rtti` (MSVC `/EHs-c- /GR-`) using `std::expected<T, E>` internally and `Sage2Result` across strict C11 POD tables.
5. **No SQLite or Qt in Shipping Runtime:** All editor browsers, DDC indexes, and asset databases stay in `editor/` and offline tools; shipping Native AOT players consume flat binary manifests and cooked packs only.
6. **No LGPL FFmpeg / Patent-Encumbered Legacy Video Codecs:** Do not vendor Indeo 5 or LGPL `libavcodec` slices into Apache-2.0 `engine/`. Any video module must use permissive/royalty-free codecs or process/plugin isolation with clean license provenance.
7. **No Breaking of Co-Op Seams (ADR 0002 §6):** Every new movement, audio, portal, timer, or console feature must maintain the split between authoritative gameplay state and client-local cosmetic simulation, accept multi-source streaming foci, tag persistent GUIDs, and consume structured command-frame inputs.

---

## 4. Feature-Parity Proposal for SAGE2

The 15 proposals below close every verified functional gap between SurrealEngine and SAGE2 using SAGE2-native designs. Each maps to an existing milestone (M9–M11) or a focused cross-cutting track, specifies a concrete C11 ABI seam, and defines measurable exit criteria.

---

### Track A — Runtime Diagnostics, Developer Console & Script Introspection

#### P1. Cross-Platform Out-of-Process Crash Reporter & Diagnostic Bundle
- **SurrealEngine baseline:** `Utils/CrashReporter.cpp` (Win32 SEH minidump + macOS `sigaction`/`.ips` parser), `Utils/Exception.cpp` (dual native+script stacks), `UI/ErrorWindow/` (`.zip` bundle export).
- **SAGE2 design:**
  - Add `engine/src/core/crash_reporter.{hpp,cpp}` (engine-private, signal-safe, zero C++ exceptions) covering **macOS** (`sigaltstack` + `.ips`/symbolication), **Windows** (`SetUnhandledExceptionFilter` + `MiniDumpWriteDump`), and **Linux** (`sigaction` + `backtrace`/DWARF or `libbacktrace` — closing SurrealEngine's Linux gap).
  - Combine with M5's `VK_EXT_device_fault` GPU breadcrumbs, ring-buffered structured JSON log snapshot, engine/driver/commit metadata, and optional managed C# stack summary captured via a CoreCLR/AOT diagnostic callback.
  - On fatal fault, spawn a lightweight out-of-process crash viewer (`--show-crash-report <bundle>`) in both Player and SAGE·Lab (closing SurrealEngine's missing editor hook) that exports a single redacted `.zip` diagnostic bundle.
- **C11 ABI:** Extend `sage2_telemetry_abi.h` (`crash_reporter_init`, `crash_add_breadcrumb`, `log_dump_json`).
- **Placement:** Parallel quality-of-life task alongside **M9** (and Linux/Windows qualification).
- **Exit gate:** Automated subprocess crash-trigger CTest verifies dump + JSON log + GPU breadcrumb capture on fatal signal/abort with zero hangs and clean bundle schema.

#### P2. Reflection-Free Developer Console (`get`/`set`/`exec`), CVar Registry & Input Aliases
- **SurrealEngine baseline:** `Engine.cpp` (`ConsoleCommand`, `ExecCommand`, `InputCommand`, `get`/`set`, `stat render|audio`, `setres`, `|`-chained subcommands, `button`/`axis` bindings, non-destructive `SE-*.ini` config layering).
- **SAGE2 design:**
  - Introduce a C++23 **CVar & Command Registry** (`engine/src/core/console.{hpp,cpp}`) supporting typed variables (`bool`, `int32`, `float`, `string`), flags (`ARCHIVE`, `CHEAT`, `READONLY`, `REQUIRES_RESTART`), and `|`-piped command parsing.
  - Extend `Sage2.SourceGen` with a `[Sage2Exec("cmd_name")]` attribute generating zero-reflection, AOT-compatible command dispatch tables registered at startup (mirroring UE1 `exec` functions safely under Native AOT).
  - Add a **Key/Gamepad Action & Axis Binding Layer** (`engine/src/core/input_map.{hpp,cpp}`) translating physical keys/axes + `|`-chained aliases into ADR 0002's structured per-player command frames (`Sage2InputState`), persisted via **non-destructive user config overlays** (read shipped defaults -> write delta to user config dir).
  - Add an in-game toggleable drop-down console & live `stat render|world|audio|physics` HUD widget rendered via M4's `Sage2OverlayApi` (fed by M5's `Sage2TelemetryApi`), plus a Console tab in SAGE·Lab.
- **C11 ABI:** New `include/sage2/sage2_console_abi.h` (`Sage2ConsoleApi`: `cvar_register`, `cvar_get`/`set`, `cmd_register`, `exec`, `complete`, `input_bind`, `config_save_user`).
- **Placement:** **M9 / M10 boundary** (high daily developer velocity for M9–M11 look-dev and gameplay tuning).
- **Exit gate:** CTests cover CVar round-trip, Roslyn-generated `[Sage2Exec]` invocation in both CoreCLR hot-reload and Native AOT, `|`-piped alias execution, non-destructive config save/reload, and C11/C# ABI parity.

#### P3. Live Entity/Script Introspection & Diagnostic REPL (Debugger Parity)
- **SurrealEngine baseline:** `SurrealDebugger` (`DebuggerApp.cpp`, `Commandlet/VM/*`: regex actor query `print /regex prop`, live function call `trace`, `break error`, callstack & locals).
- **SAGE2 design:**
  - Rather than building a custom bytecode debugger (C# already has full native IDE debugging via CoreCLR/Rider/VS Code), provide the **engine-side live inspection superpower** that makes `SurrealDebugger` uniquely productive:
    - **Query & Trace Console** in SAGE·Lab and headless CLI (`inspect /regex [component|prop]`, `watch <entity> <prop>`, `trace <event|script_type>`).
    - Leverage Roslyn SourceGen metadata (`Sage2ScriptTypeDesc`/`Sage2PropertyDesc`) + EnTT component reflection descriptors so authors can inspect/mutate any entity or script property live in both CoreCLR and Native AOT builds without runtime reflection.
    - Expose a **Break-on-Error / Assert Trap** mode in dev builds that pauses simulation (`SetPause(true)`), highlights the offending entity in SAGE·Lab's viewport, and captures its recent event trace.
- **C11 ABI:** Extend `sage2_gameplay_abi.h` / `sage2_console_abi.h` with entity-filter query iterators and structured trace-ring callbacks.
- **Placement:** **M10 / M11** (pairs with SAGE·Lab authoring scale).
- **Exit gate:** CTest verifies regex entity inspection, live property watch/edit over C11, and zero allocations in the trace ring buffer when disabled.

---

### Track B — Spatial Audio, Interactive Music & Lip-Sync (Fold into M10 §2)

#### P4. Headless `NullAudio`, Loop Points, Tracker/Subsection Music & Real-Time Speech Lip-Sync
- **SurrealEngine baseline:** `Audio/NullAudio/` (wall-clock virtual channels), `dr_wav` `smpl` loop points, `OpenMPT` tracker music with `select_subsong` subsection switching, `r8brain` resampling, and `USound.cpp` KissFFT 10 Hz speech-to-phoneme analysis.
- **SAGE2 design:**
  - Keep M10's planned core audio stack (lock-free streaming QOA/Opus/WAV/FLAC banks, 3D spatialization + true source/listener Doppler, Jolt raycast occlusion, Hadamard FDN reverb zones, authorable DSP buses — already surpassing SurrealEngine's stubbed reverb/occlusion).
  - Add four verified SurrealEngine capabilities directly into M10 §2's specification:
    1. **Deterministic `NullAudio` Backend:** Clock-driven virtual voice tracker so headless CTests, CI runs, and future co-op servers step audio lifetimes/callbacks deterministically without OS audio hardware.
    2. **Sample-Accurate Loop Points & Smooth Music Transitions:** Parse WAV `smpl` / OGG/Opus loop tags and implement beat/bar-aligned **crossfades and subsection transitions** (fixing SurrealEngine's abrupt-cut `TODO`).
    3. **Optional Tracker Module Decoder (`libopenmpt`, vendored/gated):** Enables compact, dynamically-branching retro/procedural soundtracks with subsong switching through the same streaming `AudioSource` abstraction.
    4. **Real-Time Audio-to-Phoneme / Envelope Analyzer:** Compute lightweight FFT spectral band ratios on dialogue buses (zero audio-thread allocations, ring-buffered to simulation thread) to output phoneme/viseme weights directly into M10's facial blendshapes.
- **C11 ABI:** New `include/sage2/sage2_audio_abi.h` (`Sage2AudioApi`: device/null-backend selection, voice play/stop/priority/loop, 3D pose/velocity, reverb zone params, music section crossfade, phoneme/envelope readback).
- **Placement:** **M10 §2** (explicit requirements added to M10 acceptance).
- **Exit gate:** Headless `NullAudio` CTest verifies voice priority stealing, `smpl` loop wrap, smooth crossfade curves, zero audio-callback heap allocations (hooked allocator check), and deterministic phoneme classification on a reference speech WAV.

---

### Track C — Kinematic Gameplay, Zones, Portals, Cutscenes & Travel (Bridge M9–M11)

#### P5. Kinematic Character Controller, Physics Volumes & Moving-Platform Carriers
- **SurrealEngine baseline:** `UActor_PhysWalking/Falling/Swimming/Flying/Rolling/MovingBrush.cpp` (50 Hz substep, step-up, slope limit, ledge guard, air control, buoyancy/water-exit step-up, ladders, 8-keyframe mover carrying `BasedActors` with translation + yaw + encroachment callbacks) and `UActor_Zone.cpp` (body/foot/head zone transitions).
- **SAGE2 design:**
  - Build a first-class **Kinematic Character Controller** on Jolt's `JPH::CharacterVirtual` (`JPH_DOUBLE_PRECISION`, 64-bit LWC) exposing explicit movement modes: `Grounded` (step-up, walkable slope angle, ledge/cliff guard, ground friction from M9 Surface Clipmap), `Airborne` (gravity, air control, terminal velocity), `Swimming` (buoyancy + M9 water surface height + water-exit step-up), `Flying`, `Climbing` (ladder/surface volumes), and `Ragdoll` handoff (M10).
  - Add **Kinematic Movers / Carriers** (`JPH::EMotionType::Kinematic` with keyframed/spline motion, automatic carrier velocity + yaw transfer to grounded entities, and fixed encroachment/blocking callbacks — avoiding SurrealEngine's `EncroachingActors` bug).
  - Add **Spatial Physics & Environment Volumes** (box/sphere/convex Jolt sensors + optional height bounds) with distinct **body, foot, and head probe queries** firing `VolumeEnter`/`VolumeExit` events that drive gravity, drag, currents, hazard/drowning timers, and audio reverb zones.
  - Expose general **Spatial Query APIs** (raycast, swept capsule/box/sphere, overlap, line-of-sight) across the C11 boundary for C# gameplay and AI.
- **C11 ABI:** Extend `sage2_gameplay_abi.h` (v2) or add `include/sage2/sage2_character_abi.h` (`Sage2CharacterApi` + `Sage2SpatialQueryApi`).
- **Placement:** **M9/M10** (natural consumer of M9 water/wetness friction and prerequisite for M10 Motion Matching).
- **Exit gate:** Deterministic Jolt/C# CTests covering stair step-up, slope slide, ledge guard, moving/rotating elevator platform carry + encroachment, swimming buoyancy + shore exit, and 64-bit LWC coordinate invariance at 10 km from origin.

#### P6. Recursive Portals, Planar Mirrors & 3D Skyboxes
- **SurrealEngine baseline:** `Render/VisiblePortal.cpp`, `VisibleFrame.cpp`, `UWarpZoneInfo.cpp` (stencil + hardware clip-plane recursion up to depth 4 for `SkyZone`, `WarpZone`, and `Mirrored` surfaces + gameplay `Warp`/`UnWarp`).
- **SAGE2 design:**
  - Integrate a **Bounded Multi-View Portal Pass** (configurable depth cap, default ≤ 4) into M5's Sync2 `RenderGraph`:
    - **3D Skybox Volume:** Render a miniaturized/remote skybox scene region (or floating distant landmark diorama) composited behind the main depth buffer using synchronized camera orientation + scaled offset.
    - **Planar Mirrors & Euclidean Warp Portals:** Render portal destination views into pooled transient VMA render targets (or stencil-masked sub-passes with **oblique near-plane projection clipping** under Reverse-Z, eliminating the need for shader `gl_ClipDistance` workarounds on MoltenVK and supporting mirrors inside portals cleanly).
    - **Unified Gameplay + Physics Portal Math:** Provide `portal_transform_point/dir/pose` and portal-aware raycasts/teleports (`Warp`/`UnWarp` parity, fixing SurrealEngine's "traces cannot go through portals" bug) with seamless momentum/camera preservation.
- **C11 ABI:** New `include/sage2/sage2_portal_abi.h` (`Sage2PortalApi`: portal/mirror/skybox volume CRUD, link pairing, recursion budget, transform & portal-aware raycast).
- **Placement:** **Post-M9 / M10 optional rendering module** (clean Render Graph extension; zero cost when no portals are active in a scene).
- **Exit gate:** Visual capture & CTest proving a live room with a mirror, a recursive twin-portal corridor (depth 2–3), and a 3D skybox passes Vulkan validation with 0 hazards, accurate Reverse-Z oblique clipping, and a projectile/raycast traversing a warp portal cleanly.

#### P7. Entity Timers, `LifeSpan`, `Touch` Events & AOT-Safe Latent State Machine (C# SDK)
- **SurrealEngine baseline:** `UActor::Tick` (`SetTimer`, `LifeSpan`/`Expired`, `Touch`/`UnTouch`), `VM/Frame.cpp` (actor `state` machine with `GotoState`/`BeginState`/`EndState` and latent actions `Sleep`, `MoveTo`, `FinishAnim`, `FinishInterpolation`).
- **SAGE2 design:**
  - Keep C++ core lean: add lightweight deterministic **Entity Timers**, **`LifeSpan` auto-expiry**, and **Trigger `Touch`/`UnTouch` enter/stay/exit edge tracking** (derived from Jolt sensor contacts) in `engine/`.
  - In `sdk/csharp/Sage2.Gameplay/` (pure AOT-safe C#, zero reflection, zero per-tick allocations), provide a **Typed State Machine & Latent Coroutine Runner** (`[Sage2State]`, `GotoState`, `WaitSeconds`, `WaitMoveTo`, `WaitAnim`, `WaitSpline`) backed by value-type state structs and Roslyn SourceGen — matching UnrealScript's famously clean gameplay authoring ergonomics while preserving CoreCLR hot-reload and Native AOT compatibility.
- **C11 ABI:** Minimal timer/lifespan/trigger-edge additions to `sage2_gameplay_abi.h`.
- **Placement:** **M10** (directly supports M10 character/AI/gameplay scripting).
- **Exit gate:** CTests in both CoreCLR (including mid-state hot-reload quiesce) and Native AOT verifying deterministic timer cadence, `LifeSpan` teardown, sensor enter/exit edges, and latent state transitions.

#### P8. Spline Cutscene / Camera Rail Tracks (`PHYS_Interpolating` Parity)
- **SurrealEngine baseline:** `UActor_PhysInterpolating.cpp` (linked `UInterpolationPoint` splines interpolating location, rotation, view rotation, speed/rate, `TimeDilation`, FOV, and fullscreen flash/fade).
- **SAGE2 design:**
  - Extend M4's existing `Sage2SplineApi` (`engine/src/geom/spline.hpp`) with a **Keyframed Sequencer / Camera Rail Track** (`SplineTrack`): evaluates arc-length or time-parameterized pose (position + squad/RMF orientation), camera FOV, global/local time-dilation, exposure/screen-tint flash, and discrete event triggers (for audio/VFX cues).
  - Render spline paths and keyframe frusta in SAGE·Lab's viewport with M3 gizmo editing and undo support.
- **C11 ABI:** Extend `sage2_spline_abi.h` (`Sage2SplineTrackKey`, `track_evaluate`, `camera_rail_bind`).
- **Placement:** **M10 / M11** (lightweight extension over shipped M4 splines).
- **Exit gate:** Deterministic evaluation CTest + live camera-rail showcase exercising FOV sweep, time-dilation ramp, and screen-flash blend with clean history resets for M7 TAA.

#### P9. URL-Addressed Level Loading, Travel Manifests & Atomic Saves (Align with M11 §2)
- **SurrealEngine baseline:** `UnrealURL.cpp` (`map#spawn?opt=val`), `ObjectTravelInfo.cpp` (transitive player/inventory travel serialization across map loads), `PackageWriter.cpp` (atomic `.tmp -> .old` save slots).
- **SAGE2 design:**
  - Formalize a **Scene/World Travel URL & Carryover Manifest** (`map_or_world#spawn_guid?mode=...&difficulty=...`): before unloading the current scene/world partition, serialize entities tagged `SAGE2_PERSIST_TRAVEL` (player state, inventory, quest flags) into a versioned binary travel blob, load the target scene/world, and rehydrate them at the destination spawn point.
  - Pair this directly with M11's **versioned atomic save-game writer** (write-to-temp -> checksum/fsync -> atomic rename -> keep previous slot backup on failure), preserving persistent 128-bit GUIDs and explicit authority tags (ADR 0002 §6).
- **C11 ABI:** Extend `sage2_scene_abi.h` / new `sage2_persistence_abi.h` (`world_travel`, `save_slot_write`, `save_slot_read`, `save_slot_enumerate`).
- **Placement:** **M11 §2**.
- **Exit gate:** CTests proving atomic crash-recovery (truncated `.tmp` leaves prior save intact), cross-scene travel preserving player/inventory state, and zero dangling `Sage2Entity` or `AssetHandle` serialization.

---

### Track D — Dynamic Textures, HDR Output, In-Game UI & Video

#### P10. Offscreen Render-to-Texture (`ScriptedTexture` / PiP), GPU Procedural Textures & Billboards/Coronas
- **SurrealEngine baseline:** `UScriptedTexture` (offscreen canvas bound onto world surfaces), `UViewportWindow` (picture-in-picture world view), `UFireTexture`/`UWaterTexture` (animated procedural textures), `VisibleSprite` (billboards), `VisibleCorona` (occluded light flares).
- **SAGE2 design:**
  - **Render-to-Texture (RTT) & Diegetic UI Surfaces:** Expose pooled `RenderGraph` offscreen render targets as bindless `TextureHandle`s in `AssetPool<Texture>`. Allow either a secondary camera (security cameras, scopes, PiP monitors) or an offscreen M4 `Sage2OverlayApi` 2D SDF/text pass to render into a world material texture at a configurable refresh rate (throttled per-target, zero stall).
  - **GPU Compute Procedural Textures:** Provide a lightweight Vulkan compute procedural-surface interface (e.g., animated fire/ember, ripple/caustics, noise/scroll textures updating bindless storage images on a budget) — cleanly modernizing UE1's CPU `P8` `FractalTexture` family.
  - **World-Space Billboards & Occluded Coronas:** Add instanced camera-facing sprites (with flipbook animation) and depth/Hi-Z-occluded additive light coronas/flares coupled to M7's clustered lights.
- **C11 ABI:** Extend `sage2_graphics_abi.h` / `sage2_overlay_abi.h` (`rtt_create`, `rtt_render_camera`, `rtt_render_overlay`, `sprite_push`, `corona_desc` on lights).
- **Placement:** **M9 / M10** (Billboards/Coronas pair with M10 VFX; RTT pairs with M10/M11 diegetic UI).
- **Exit gate:** Live scene rendering a security-camera PiP monitor + diegetic 2D SDF terminal screen on a 3D mesh + Hi-Z-occluded lantern coronas with 0 Vulkan Sync2 validation errors.

#### P11. Native HDR Swapchain Output (HDR10 / Linear scRGB) & Output Calibration
- **SurrealEngine baseline:** `VulkanRenderDevice` / `D3D11RenderDevice` `HDR_MODE` (`VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT` / `DXGI_FORMAT_R16G16B16A16_FLOAT`, `HdrScale`, display gamma/contrast/saturation/brightness controls).
- **SAGE2 design:**
  - Probe `VK_EXT_swapchain_colorspace` on instance/surface creation; support runtime switching between SDR (`SRGB_NONLINEAR`) and HDR (`HDR10_ST2084_EXT` and/or `EXTENDED_SRGB_LINEAR_EXT` on macOS EDR / Windows / Wayland color-management).
  - Branch M7's final ACEScg -> AgX/ACES output transform cleanly to target peak display luminance (`paper_white_nits`, `max_display_nits`) with user calibration sliders (brightness/contrast/saturation) exposed through P2's CVars and SAGE·Lab.
- **C11 ABI:** Extend `sage2_lighting_abi.h` (`Sage2DisplayOutputConfig`: SDR/HDR10/scRGB mode, peak nits, paper white, calibration).
- **Placement:** **M9 / M10** (small, self-contained pass update on M7's ACEScg pipeline).
- **Exit gate:** Capability-probing CTest verifies graceful fallback to SDR on non-HDR surfaces, ST.2084 / scRGB shader math verification tests pass, and zero swapchain recreate validation errors.

#### P12. Retained In-Game UI Framework & Localization Layer
- **SurrealEngine baseline:** `UCanvas` (word-wrap, hotkey underlines, DPI/CRT scaling), 22 Deus Ex `UWindow` widgets (`Root`, `Modal`, `Button`, `List`, `Edit`, `Scroll`, `Tab`, `Scale`), and `.int` / `SystemLocalized/<lang>` string tables.
- **SAGE2 design:**
  - Keep rendering inside M4's GPU SDF + Bézier `Sage2OverlayApi` (which already outperforms bitmap fonts at arbitrary DPI/4K scales), adding **rich text spans** (inline color/hotkey underline), **image/9-slice quads**, and **nested scissor clipping**.
  - Build a retained, focus-navigable **In-Game UI Widget Layer** (`sdk/csharp/Sage2.UI/`, AOT-safe C# emitting draw commands to `Sage2OverlayApi` or RTT surfaces): flex/stack layouts, `Panel`, `Button`, `Toggle`, `Slider`, `Dropdown`, `ScrollView`, `ListView`, `TextInput`, `ModalDialog`, keyboard/gamepad focus traversal, and mouse hit-testing.
  - Add a **Localization Table** (`engine/src/core/l10n.{hpp,cpp}` or `Sage2.UI`) loading UTF-8 key/value locale tables (`.json`/`.toml`) with fallback locale chaining and live language switching (closing SurrealEngine's `.int` parity cleanly without legacy 8-bit codepages).
- **C11 ABI:** Extend `sage2_overlay_abi.h` (textured/9-slice quad primitive + glyph underline/span flags) and expose UTF-8 text-input events (`SDL_EVENT_TEXT_INPUT`) in `sage2_gameplay_abi.h`.
- **Placement:** **M10 / M11** (needed for menus, HUDs, settings screens, and diegetic terminals in *Meiro*).
- **Exit gate:** Playable settings/pause/dialog menu fixture running over both mouse and keyboard/gamepad in Native AOT player with live locale switching and 0 per-frame GC allocations in steady state.

#### P13. Patent-Free In-Engine Video / Cutscene Playback
- **SurrealEngine baseline:** `Video/VideoPlayer.cpp` + `SurrealVideo/` (AVI/Indeo5/MS-ADPCM decoder synchronized to audio clock with frame-skipping and mask compositing).
- **SAGE2 design:**
  - Introduce an optional, cleanly licensed **Video Playback Module** (`engine/src/video/`, Apache-2.0/BSD-compatible dependencies only — e.g., **dav1d** (BSD-2-Clause) for AV1 or **libvpx** (BSD-3-Clause) for VP9 in Matroska/WebM, with optional future `VK_KHR_video_decode_queue` hardware decode path; **no LGPL FFmpeg** in core engine).
  - Stream demuxed frames incrementally on M5's `JobSystem` (fixing SurrealEngine's eager full-file RAM load), upload YUV planes via M5's `StagingRingBuffer`, convert YUV -> linear RGB in a Vulkan compute/fragment pass into a bindless `TextureHandle` (usable fullscreen or on any in-world RTT surface), and slave presentation timestamps to M10's audio clock.
- **C11 ABI:** New `include/sage2/sage2_video_abi.h` (`Sage2VideoApi`: `open`, `play`, `pause`, `seek`, `stop`, `get_texture`, `get_state`).
- **Placement:** **M11** (optional shipping polish feature; feature-flagged in CMake so minimal builds omit codec weight).
- **Exit gate:** CTest decodes a deterministic royalty-free WebM/AV1 test clip headless, verifies A/V sync drift < 1 frame, bounded streaming memory, and clean ASan/UBSan/TSan teardown.

---

### Track E — AI Perception, Off-Mesh Links & Optional Narrative SDK (Fold into M10 §4)

#### P14. AI Perception, Off-Mesh `SpecialHandling` Links & Optional Narrative/Flag SDK
- **SurrealEngine baseline:** `UPawn_AI.cpp` (3-point LOS, vision cone, staggered sight updates, 2-slot noise propagation `MakeNoise`/`HearNoise`), `UPawn_Path.cpp` (`ReachSpec` flags/costs, `SpecialHandling` for doors/lifts, reachability simulation), `UScriptedPawn.cpp` (alliance hostility matrix), `UFlagBase` + `UConversation`.
- **SAGE2 design:**
  - Ensure M10 §4's tiled navmesh + 3D volumetric navigation explicitly includes:
    1. **Typed Off-Mesh / Special-Action Links** (doors, ladders, lifts, jump/vault arcs) with per-agent capability flags and dynamic traversal cost modifiers (fixing SurrealEngine's ignored `reachFlags`/`ExtraCost`).
    2. **Unified Perception System:** Staggered-budget multi-point sight cones (using Jolt raycasts), acoustic noise event bus (integrating with M10 audio events so footsteps/gunfire/impacts naturally alert AI), and faction/alliance hostility matrices.
    3. **Optional Narrative & Persistent Flag Package (`sdk/csharp/Sage2.Narrative/`):** Keep story flags (typed `bool`/`int`/`float`/`string` with expiration) and branching conversation/dialogue graphs strictly in the C# SDK backed by P9/M11 atomic save state — never hardcoded into C++ `engine/`.
- **C11 ABI:** Part of M10's `include/sage2/sage2_nav_abi.h` (path queries, off-mesh link registration, perception queries).
- **Placement:** **M10 §4** (nav/perception) + **M11** (optional C# narrative/flag persistence).
- **Exit gate:** M10 crowd/navigation CTest verifies A*/cost-weighted pathing across dynamic off-mesh door/lift links, staggered sight/hearing alerts, and faction filtering at 1,000+ tiered agents within budget.

---

### Track F — Headless Commandlets, Archive Packaging & Editor Viewport Modes (Fold into M11)

#### P15. Unified Headless `sage2_cli` Commandlets, Archive Packing & 4-Pane Orthographic Viewports
- **SurrealEngine baseline:** `Commandlet/` (`export`, `compile`, `collision`, `native`), `Tools/Zipdir` (`.pk3` resource archives), `UI/Launcher/` (multi-install/profile launcher), `UI/Editor/Editor2DViewport.cpp` (4-pane `Top`/`Front`/`Side`/`3D` orthographic wireframe layout).
- **SAGE2 design:**
  - **Headless `sage2_cli` Commandlet Runner (`tools/sage2_cli/`):** Unify batch developer & CI workflows under one deterministic non-interactive CLI (`sage2_cli cook`, `export`, `validate-scene`, `pso-precompile`, `nav-bake`, `collision-probe`, `pack`) with strict exit codes and JSON diagnostics (improving on SurrealEngine's interactive-only debugger commandlets).
  - **Content-Hashed Read-Only Pack Archives (`.sage2pak`):** Complement M2/M8 flat manifests and 64 KiB streaming pages with a single-file read-only pack container (LZ4/uncompressed aligned blocks + SHA-256/FNV integrity header, mmap/pread friendly) for clean shipping distribution and mod/DLC overlay mounting.
  - **SAGE·Lab 4-Pane / Orthographic Wireframe Toggle:** Add an optional single-view ↔ quad-view (`Top` / `Front` / `Side` orthographic wireframe + `Perspective 3D`) mode in SAGE·Lab's viewport (implemented via `RenderGraph` orthographic wireframe passes over the existing scene/collision geometry) to accelerate architectural greyboxing and vertical-level layout.
- **C11 ABI:** Extend `sage2_viewport_abi.h` with orthographic projection & wireframe overlay flags; `sage2_cli` calls existing engine/cooker APIs directly.
- **Placement:** **M11** (with quad-viewport toggle optionally earlier whenever level authoring needs it).
- **Exit gate:** Headless `sage2_cli` CTests verify round-trip `.sage2pak` packing/mounting/corruption-rejection and deterministic exit codes; SAGE·Lab capture verifies live 4-pane orthographic + 3D rendering with 0 Vulkan validation errors.

---

## 5. Prioritized Integration Matrix

| ID | Proposal | Priority | Target Milestone | Primary Owner | C11 ABI Surface | Co-Op & AOT Safe |
| --- | --- | --- | --- | --- | --- | --- |
| **P1** | Cross-Platform Out-of-Process Crash Reporter & Bundle | **P0** | M9 (parallel) | `engine/src/core/` + `runtime/` + `editor/` | `sage2_telemetry_abi.h` | Yes (no-exc, signal-safe) |
| **P2** | Reflection-Free Console (`get`/`set`/`exec`), CVars & Input Aliases | **P0** | M9 → M10 | `engine/src/core/` + `sdk/csharp/Sage2.SourceGen` | `sage2_console_abi.h` | Yes (command-frame input, SourceGen AOT) |
| **P5** | Kinematic Character Controller, Movers, Spatial Volumes & Queries | **P0** | M9 → M10 | `engine/src/physics.*` (Jolt `CharacterVirtual`) | `sage2_character_abi.h` | Yes (authoritative 64-bit LWC) |
| **P4** | Audio Parity (`NullAudio`, Loop Points, Tracker/Subsong, FFT Lip-Sync) | **P1** | M10 §2 | `engine/src/audio/` | `sage2_audio_abi.h` | Yes (headless `NullAudio` for servers) |
| **P7** | Timers, `LifeSpan`, `Touch` Edges & AOT Latent State Machine | **P1** | M10 §1 | `engine/` + `sdk/csharp/Sage2.Gameplay/` | `sage2_gameplay_abi.h` | Yes (value-type AOT states) |
| **P10** | Render-to-Texture (PiP/Diegetic), GPU Procedural Tex & Coronas/Sprites | **P1** | M10 §3 | `engine/src/render/` | `sage2_graphics_abi.h` / `overlay` | Yes (cosmetic client-local GPU) |
| **P11** | Native HDR Swapchain Output (HDR10 / Linear scRGB) & Calibration | **P1** | M9 / M10 | `engine/src/render/` | `sage2_lighting_abi.h` | Yes (display-local output) |
| **P14** | AI Perception (Sight/Noise/Factions), Off-Mesh Links & Narrative SDK | **P1** | M10 §4 | `engine/src/nav/` + `sdk/csharp/Sage2.Narrative/` | `sage2_nav_abi.h` | Yes (authoritative AI/nav) |
| **P8** | Spline Cutscene / Camera Rail Tracks (`PHYS_Interpolating`) | **P2** | M10 / M11 | `engine/src/geom/spline.*` | `sage2_spline_abi.h` | Yes (deterministic eval) |
| **P12** | Retained In-Game UI Toolkit & Localization Layer | **P2** | M10 / M11 | `sdk/csharp/Sage2.UI/` + `engine/` | `sage2_overlay_abi.h` | Yes (AOT C#, UTF-8 slices) |
| **P9** | URL Level Loading, Travel Manifests & Atomic Saves | **P2** | M11 §2 | `engine/src/world/` | `sage2_persistence_abi.h` | Yes (128-bit GUIDs, authority tags) |
| **P15** | Headless `sage2_cli` Commandlets, `.sage2pak` Archives & Quad Viewports | **P2** | M11 §1/§4 | `tools/sage2_cli/` + `editor/sagelab/` | `sage2_viewport_abi.h` | Yes (zero SQLite in runtime) |
| **P3** | Live Entity/Script Introspection REPL & Trace Hooks | **P2** | M11 | `engine/` + `editor/sagelab/` | `sage2_console_abi.h` | Yes (SourceGen metadata) |
| **P6** | Recursive Portals, Planar Mirrors & 3D Skyboxes | **P3** | Post-M9 / M10 opt. | `engine/src/render/` + `physics` | `sage2_portal_abi.h` | Yes (multi-focus + portal raycast) |
| **P13** | Patent-Free In-Engine Video Playback (AV1/VP9 WebM) | **P3** | M11 opt. | `engine/src/video/` (optional CMake target) | `sage2_video_abi.h` | Yes (permissive BSD codec) |

---

## 6. Recommended Sequencing (Without Disrupting M9)

1. **Finish M9's active physical-world deliverables first** (Reactive Froxel Fog, 3-Tier Water, GPU XPBD Cloth/Hair — per [ROADMAP.md](ROADMAP.md)).
2. **Land the high-leverage P0 spine immediately at the M9 -> M10 transition:**
   - **P1 (Crash Reporter)** and **P2 (Console/CVars/Input Aliases)** pay dividends across every remaining milestone and Linux/Windows bring-up.
   - **P5 (Kinematic Character Controller, Movers & Spatial Volumes)** directly unlocks playable traversal over M8's open world and M9's water/wetness fields, and forms the physical foundation for M10's Motion Matching.
3. **Fold P4, P7, P10, P11, and P14 directly into M10's planned gates** so audio, character states, VFX/billboards/RTT, HDR output, and AI perception/links are designed once and verified together under M10's 16.67 ms city/battlefield gate.
4. **Fold P3, P8, P9, P12, P13, and P15 into M11** as part of production authoring, UI/localization, saves/travel, CLI tooling, and zero-stutter Native AOT shipping export.
5. **Gate P6 (Recursive Portals/Mirrors/3D Skyboxes)** as an opt-in rendering feature track once M9–M10's core Render Graph passes stabilize, ensuring zero overhead when a scene does not place portal volumes.

---

## 7. Provenance & Evidence Notes

- **SurrealEngine reference inspected:** `reference/SurrealEngine/` @ `cb701459e6d15b307b53a5aecf01f3313ae59da0`. No files inside `reference/SurrealEngine/` or `legacy/sage/` were modified.
- **Verification method:** Static source inspection across all top-level SurrealEngine subsystems (`Audio/`, `Collision/`, `Commandlet/`, `Compiler/`, `Editor/`, `GC/`, `Light/`, `Native/`, `Package/`, `Packages/`, `Render/`, `RenderDevice/`, `UI/`, `Utils/`, `VM/`, `Video/`, `SurrealGPU/`, `SurrealVideo/`, `SurrealWidgets/`, `Tools/Zipdir/`) cross-checked against SAGE2's implemented headers (`include/sage2/*.h`), engine modules (`engine/src/`), editor (`editor/sagelab/`), C# SDK (`sdk/csharp/`), and ratified roadmap ([ROADMAP.md](ROADMAP.md), [ADR 0001](decisions/0001-sage2-architecture.md), [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md)).
- Every future proposal adopted into SAGE2 must follow SAGE2's gate policy: add C11/C# ABI layout parity checks, pass ASan/UBSan/TSan and Vulkan validation with 0 errors/warnings, keep SQLite/Qt out of shipping Native AOT builds, and record actual test/capture evidence under `docs/evidence/`.
