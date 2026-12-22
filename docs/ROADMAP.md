# SAGE2 roadmap — one finished scene, then a game loop

**Direction:** [SEED.md](../SEED.md). **Baseline date:** 2026-12-21.
**Current delivery:** Milestones 0, 1, 2, 3, and 4 complete on macOS arm64 (bootstrap, M0.1 C++23 core/C11 ABI, M0.2 dual-mode C# host, M0.3 Vulkan 1.3+ player & redesigned SAGE·Lab Qt6 shell, M1 Laura-inspired Vulkan 1.3+ compute path tracer + Look-Dev showcase, M2 Gameplay & Authoring Loop with Roslyn SourceGen/SQLite AssetDB/Jolt/MarbleCourse, M3 Viewport Ray-Picking, 3D Gizmo, Selection Outlines & Playable Native AOT SDL3 Runtime, and M4 Physical Atmosphere LUTs, RMF Spline Geometry & GPU Vector HUD — 45/45 CTests + 11/11 ASan/UBSan passing).
**Next task:** Linux/Windows cross-platform qualification or post-M4 roadmap selection. See [M4 acceptance evidence](evidence/M4-2026-12-21.md).

SAGE v1 remains a frozen C99 baseline. SAGE2 starts a new C++23 engine with
C#/.NET 10 gameplay, a pure C11 ABI, Vulkan 1.3+, and the Qt6 Widgets
SAGE·Lab editor. The first product proof is one finished showcase scene.
The second is a usable gameplay and authoring loop around that scene.
Feature breadth and comparisons with RAGE or Unreal are not acceptance gates.

## Status and sequencing

| Stage | Status | Exit evidence |
| --- | --- | --- |
| Repository bootstrap | Complete | Fresh live-main SAGE reference, 12 pinned dependency snapshots, source hashes, layout, roadmap, bootstrap CTest checks |
| M0.1 — workspace, core data, C11 ABI | Passed on macOS arm64, 2026-12-15 | 7/7 CTests under Apple Clang 21; 7/7 under Clang 23 + ASan/UBSan; [report](evidence/M0.1-2026-12-15.md) |
| M0.2 — C# JIT/reload and Native AOT | Passed on macOS arm64, 2026-12-15 | 11/11 combined CTests; C11/CoreCLR/AOT layout parity; AOT 60 ticks; six JIT runs, seven collected ALCs; [report](evidence/M0.2-2026-12-15.md) |
| M0.3 — Vulkan player and Qt shell | Passed on macOS arm64, 2026-12-15 | 17/17 combined CTests; SDL3 & SAGE·Lab Qt6 live presentation, 0 validation errors/warnings, shared Qt audit; [report](evidence/M0.3-2026-12-15.md) |
| M1 — look-dev showcase | Passed on macOS arm64, 2026-12-15 | 25/25 combined CTests; textured glTF/HDR ingest, SAH BVH, 3-pass Sync2 scheduler, Vulkan compute path tracer, À-Trous denoiser, volumetric fog, bloom, auto-exposure, AgX/ACES, live shader hot-reload, fixed + moving orbit captures, p50=0.34–0.43 ms; [report](evidence/M1-2026-12-15.md) |
| M2 — gameplay and authoring | Passed on macOS arm64, 2026-12-15 | 30/30 combined CTests; Roslyn SourceGen (`SAGE2001`–`SAGE2003`) & zero-reflection C11 Script Inspector, editor-only SQLite Asset DB & byte-deterministic manifest cooker, Jolt Physics v5.7.0, OBJ + Beer-Lambert glass/checkerboard, playable MarbleCourse in CoreCLR reload & zero-SQLite/Qt Native AOT player; [report](evidence/M2-2026-12-15.md) |
| M3 — viewport picking, gizmo, outlines & playable runtime | Passed on macOS arm64, 2026-12-15 | 33/33 combined CTests; C11 `Sage2ViewportApi`, exact SAH BVH ray-picking, GPU amber silhouette outline, analytical 3D Translate/Rotate/Scale gizmo + QUndoStack drag, live Native AOT SDL3 playable MarbleCourse (zero CoreCLR/SQLite/Qt); [report](evidence/M3-2026-12-15.md) |
| M4 — physical atmosphere, RMF splines & GPU vector HUD | Passed on macOS arm64, 2026-12-21 | 45/45 combined CTests + 11/11 ASan/UBSan; C11 `Sage2AtmosphereApi`/`Sage2SplineApi`/`Sage2OverlayApi` parity, Hillaire Transmittance/Sky/3D Aerial LUTs + triangular-PDF IGN dithering, Double-Reflection RMF road/tube BVH extrusion, pure C++23 TrueType SFNT parser + 3× supersampled GPU quadratic Bézier text & 2D SDF overlays, live SDL3 & Qt6 SAGE·Lab showcases (0 validation errors/warnings); [report](evidence/M4-2026-12-21.md) |

Run M0.1 → M0.2 → M0.3 in order, keeping earlier CTests green before advancing.
The bootstrap's `bootstrap.*` tests only check repository provenance and source
integrity. They cannot satisfy any M0 gate. Native and managed work now has
`m01.*` and `m02.*` tests. The headless player is implemented; graphics/editor
presentation remains future work.

## Transition from SAGE v1

The authoritative old roadmap is preserved unedited at
[`legacy/sage/docs/ROADMAP.md`](../legacy/sage/docs/ROADMAP.md), from live
`main` commit `4bd0caded62919652bfb0170b7072fcf8f91c7a4`.
Its [qualification policy](../legacy/sage/qualification/README.md),
[M33 render graph](../legacy/sage/docs/M33_RENDER_GRAPH.md),
[M34 content builds](../legacy/sage/docs/M34_CONTENT_BUILDS.md),
[M35 scenes/saves](../legacy/sage/docs/M35_SCENES_AND_SAVES.md),
[M36 scripting](../legacy/sage/docs/M36_SCRIPTING_AND_GRAPHS.md), and
[M37 host/game slice](../legacy/sage/docs/M37_HOST_AND_MARBLE_SLICE.md)
are reference material, not a dependency chain for SAGE2.

V1's roadmap contains historical status tables that do not all agree with its
newer implementation notes. For example, M37 is still planned in the roadmap,
but its dedicated document records an implemented 3D host, MarbleCourse, and
revision-specific test/capture evidence. Keep that evidence attached to v1;
neither its successful tests nor its remaining gaps transfer automatically.
The [baseline record](migration/sage1-baseline.json) pins the original files.

### Migration decisions

Here **adapt** means selectively port an algorithm or test after reviewing its
dependencies, ownership, license and new ABI behavior. It never means link
the entire old engine. Old milestone numbers are prefixed **v1** below; new
M0/M1/M2 are a separate sequence.

| V1 scope | SAGE2 disposition | New owner / trigger |
| --- | --- | --- |
| v1 M0 frame pacing; M1 HAL, allocator/VFS/jobs | Adapt fixed-tick, interpolation and timing lessons; SDL3 desktop host. Keep failure/ownership discipline; replace the custom portability scaffolding only as needed | M0 player lifecycle; M2 fixed gameplay tick. A broad job system is demand driven |
| v1 ECS and M32 access/scheduling | Replace the custom ECS with `entt::basic_registry<std::uint64_t>`; adapt stale-handle and transform tests. Do not port the scheduler first | M0.1 |
| v1 M2 multi-backend RHI, M4 renderer; G-track | Replace with direct Vulkan 1.3+, volk/VMA, dynamic rendering, Sync2 and bindless descriptors. No GL/GLES, native Metal, CUDA or backend-vtable project | M0.3 then M1 |
| v1 M3/M3.5 packs, M34 reproducible cooking; I-track | Keep stable identity, hash/dependency and reproducibility lessons. Replace runtime lookups with load-time GUID registry + typed pools. No promise of `.sagepack`/`SAGEBIN1` binary compatibility | M0.1 handles; M1 direct glTF ingest; M2 flat manifest/cooker |
| v1 M5 sky/weather; M8.5 hybrid screen-space lighting; M14–M18 materials; M21–M25 cinematic rendering | Adapt BSDF math tests, color, temporal and visual-reference lessons selectively. Build the bounded deferred PBR/IBL, shadows, GTAO/SSR/bounce, fog and post stack below | M1, limited to the showcase. Full weather, SSS/transmission, lens effects and probe GI wait for a scene need |
| v1 M6 physics/vehicles; M19 collision research | Use Jolt as the single initial physics foundation. Adapt body reset, contact delivery and fixed-tick tests. Vehicles and dynamic concave/SDF research are deferred | M2 basic rigid-body gameplay |
| v1 M7 animation/ragdolls; M40–M41 character production | Preserve as reference; do not recreate these systems for a static look-dev scene | Reconsider after M2 if the selected game needs animation |
| v1 M8 audio/radio; M50 audio production | Preserve as reference. A simple sound hook may serve an M2 scene requirement; no radio/DSP platform milestone now | Explicit game requirement after the core loop |
| v1 M9 streaming/terrain; M10 AI; M43–M45 and M49 production scale | Deferred. No streaming world, traffic/population, virtual geometry or procedural terrain prerequisite | A measured scene/game bottleneck after M2 |
| v1 M11/M36 Waka/custom VM, bindings/graphs; retained UI/React-Lua; Ω UI work | Replace gameplay with C#/.NET 10 and the new ABI. Use Roslyn registration rather than a second scripting stack. Runtime UI choice remains open | M0.2 execution modes; M2 generated registration. No Waka runtime or React-Lua carryover |
| v1 M12 VFX/destruction; M20/M20.5 Vibrant volumes; M26–M30 fluid solvers; M42/M48 authoring | Preserve research and numerical tests in v1. No fluid solver, volume codec, destruction or particle-authoring expansion before the scene is finished | Deferred beyond M2; require a concrete game need |
| v1 M13 hardware RT/NPU and proprietary GPU paths | Deferred; use the screen-space M1 stack. No native Metal or CUDA engine backend | Separate future proposal only |
| v1 M31 diagnostics/qualification | Retain the distinction between source integration, tested scope and hardware qualification; start a small evidence trail immediately | Every gate, scaled to its actual fixture |
| v1 M33 graph and GPU lifetime contracts | Adapt hazard/lifetime lessons into a small pass/barrier scheduler; do not port the full graph/RHI | M1 prerequisite, about 300–500 LOC as a sizing target |
| v1 M35 scenes/saves; S3/S4 identities/hierarchy/reflection | Keep durable GUIDs separate from transient handles. Design a new scene/component schema with generated C# metadata | M2; v1 file conversion is a separately tested tool if later required |
| v1 M37 host + MarbleCourse | Treat the actual implemented slice as a regression/design reference for fixed ordering, contact delivery, respawn and ownership. Port gameplay concepts selectively into C#, not the Waka/host stack | M2 minimal playable fixture |
| v1 M38–M39/M58 networking/services | Explicitly deferred; no replication, prediction, online accounts or service abstractions in M0–M2 | After M2 and a separate product decision |
| v1 M46/M47 lighting/material production | Pull only showcase requirements into M1. No general material graph or broad hair/fabric system | M1 bounded shading, later authoring proposal |
| v1 M51 UI/localization, M52 cinematics/capture | Minimal reproducible capture for M1 evidence; full UI/media/editor products deferred | Game-driven work after M2 |
| v1 S0–S7, old Lab/Mochibu E0–E9, M53 authoring; D-track | Replace the old editor stack with Qt6 Widgets through C11. Reuse transaction/PIE/schema lessons; do not inherit old E/S completion claims or sculptor/DCC scope | M0.3 shell; M1 debug views/hot shaders; M2 asset/inspector workflow |
| v1 M54/M59 platform/console and KUMO/RK3588/128 MiB profile | Preserve v1 as that portability baseline. SAGE2's initial matrix is macOS Vulkan portability plus Linux/Windows Vulkan desktop. KUMO, mobile, consoles and their budgets are outside this plan | No automatic platform promise; qualify actual desktop runs |
| v1 M55 packaging, M56 SDK, M57 production qualification | Carry ownership, notices and reproducible packaged-run discipline into each narrow gate. Full patching/services/ecosystem support is deferred | M0 ABI contract; M2 exported game proof |
| v1 M60 XR/Web/2D/virtual production; full capture C-track | Deferred expansion inventory, not active milestones | Separate product scope after M2 |
| Meiro V0–V3 | Keep the existing hold: no full-game restart here. A bounded room may be used only if assets are ready; Bistro or an original room is equally acceptable | M1 selects one available scene; no full Meiro dependency |

V1's good defaults survive: explicit ownership, bounded work, representative
fixtures, useful error messages, license provenance and honest evidence.
Its C99-only runtime, custom ECS, multi-backend portability ladder, custom
scripting stack, KUMO budget and sixty-milestone expansion plan do not govern
SAGE2. The new [architecture contract](decisions/0001-sage2-architecture.md)
spells out the replacement boundaries.

## Architectural commitments

| Concern | Contract |
| --- | --- |
| Engine | C++23, standard headers/PCH, no modules; engine-private no-exceptions/no-RTTI options; `std::expected` for recoverable errors; `{fmt}` fallback if required |
| Scene | EnTT 64-bit registry; C++ owns entities, transforms, renderables, cameras and lights |
| Assets | Editor SQLite/cooking → flat manifest → load-time GUID map → contiguous typed generational pools. Runtime never links SQLite |
| Handles | Asset `uint64_t`: bits 0–23 slot, 24–55 generation, 56–63 type. Validate type/generation/bounds; stale and wrong-type accesses fail. GUIDs are persistent; handles are process/world-local |
| Public waist | `include/sage2/sage2_abi.h`, strict C11 PODs, versioned/sized function tables, explicit status/Cdecl/ownership; no C++/Qt/STL types crossing |
| Gameplay | One C# game implementation; CoreCLR/hostfxr + collectible ALC for development, Native AOT for shipping. Explicit Cdecl and layout checks |
| Rendering | Vulkan 1.3+ exclusively; volk/VMA; dynamic rendering + Sync2 + bindless; Reverse-Z near=1/far=0, clear=0, `GREATER_OR_EQUAL` |
| Shader tools | Prefer Slang; GLSL/glslc is the sanctioned fallback. Select one reproducible SPIR-V compilation path per build, shared by build and later hot reload |
| Editor | MPL-2.0, dynamically linked Qt6 Core/Gui/Widgets only; engine access through C11; adopted `QVulkanInstance`/`surfaceForWindow()` |
| Dependency policy | Consume local pinned source snapshots; no configure-time downloads. External tool versions and actual redistribution notices are recorded at the gate that uses them |

## M0 — Bootstrap and vertical slice

M0 proves the architecture across a tiny native/managed/rendered slice. It
does not require a production asset database, gameplay framework or PBR scene.

### Gate M0.1 — workspace, core data and C11 ABI

**Entry:** bootstrap checks pass; read the seed and architecture decision.

**Passed on macOS arm64:** see the [M0.1 report](evidence/M0.1-2026-12-15.md)
and [implemented ABI/lifetime contract](ABI.md). Native tests are complete;
Linux/Windows execution remains separate verification. Managed layout parity
subsequently passed in [M0.2](evidence/M0.2-2026-12-15.md).

- [x] Enable C/CXX in CMake; keep C11/C++23 required and extensions off;
  introduce Ninja build/test presets for actual engine builds.
- [x] Build `sage2_engine` from `engine/`. Apply `-fno-exceptions -fno-rtti`
  privately on GCC/Clang; MSVC `/EHs-c- /D_HAS_EXCEPTIONS=0 /GR-` privately.
  No global `CMAKE_CXX_FLAGS` restrictions; third-party and Qt targets keep
  their own policies. Verify actual compile commands.
- [x] Integrate pinned EnTT v3.16.0, with
  `entt::basic_registry<std::uint64_t>`, `Transform` and `Renderable`.
- [x] Implement load-time `AssetRegistry` using unordered_dense and typed
  contiguous `AssetPool<T>` storage for meshes, textures, materials and
  shaders. Specify invalid handles, slot reuse, generation overflow and
  cross-pool/world lifetime. Components hold handles directly; frame-time
  resource access performs no GUID lookup or string comparison.
- [x] Write `sage2_abi.h`: `Sage2Entity`, `Sage2AssetHandle`, blittable PODs,
  `Sage2Result`, UTF-8 `(data,len)` slices and caller-owned buffers.
  Include `abi_version`/`struct_size` in `Sage2EngineApi` and `Sage2GameApi`;
  document negotiation, Cdecl, threading and span lifetimes before consumers.
- [x] Expose logging, entity/transform queries, asset resolution and timing;
  game table provides `init`, `shutdown`, `update(dt)`, `fixed_update(dt)`.
  No memory is freed by a different side of the ABI.

**Exit:** CTest proves asset insert/find/missing GUID behavior, slot reuse and
generation invalidation, wrong-type and out-of-bounds rejection, and EnTT
create/set/get/destroy transform round-trip. Compile a strict C11 consumer
with `_Static_assert` size/offset checks as well as a C++ consumer. Test table
version/size rejection and ownership/error behavior. Confirm engine linkage
does not include SQLite or Qt. Record compiler/STL and C++23 limitations.

### Gate M0.2 — dual-mode C# script host

**Entry:** M0.1 passes on the new engine.

**Passed on macOS arm64:** [M0.2 evidence](evidence/M0.2-2026-12-15.md) and
[implemented scripting contract](SCRIPTING.md). ABI parity is measured in both
CoreCLR and Native AOT. The SourceGen project is a stub, with real generation
still scheduled for M2. Linux/Windows execution is not claimed.

- [x] Pin a .NET 10 SDK and restore inputs; create `Sage2.Bindings`,
  `Sage2.Host`, `Sage2.SourceGen` stub and `Sage2.SampleGame` in `sdk/csharp/`.
- [x] Mirror native types with `LayoutKind.Sequential`; use
  `delegate* unmanaged[Cdecl]` and explicit Cdecl `UnmanagedCallersOnly`
  exports. Put `IsAotCompatible`, trim and AOT analyzers on shared bindings
  and gameplay. Keep reflection out of the game and bindings.
- [x] Implement CoreCLR hosting via hostfxr and a tiny bootstrapper in the
  default ALC; load the game in a collectible ALC. Resolve native hosting
  headers/libraries from the selected SDK's hosting pack with their notices.
- [x] Implement the required reload handshake: call game `shutdown` → quiesce
  all callers and zero the native game function table → release managed
  references/delegates → `alc.Unload()` → bounded GC/finalizer loop and
  `WeakReference` proof → load a fresh assembly and refill the table.
  A surviving ALC or a callback into the old game fails the gate.
- [x] Compile the **same gameplay source** using Native AOT with
  `PublishAot=true` and an exported C entry point (`NativeLib=Shared` initially;
  static linking is optional). The shipping path does not load CoreCLR or
  the reload host.
- [x] Make the headless player run a deterministic 60-tick fixture: game
  init creates an entity, updates its transform, and resolves/validates an
  asset handle through `Sage2EngineApi`.

**Exit:** CTest compares native/managed `sizeof` **and offsets** for every ABI
record and function table; runs 60 Native AOT ticks; runs 60 CoreCLR ticks,
explicit unload/reload, then 60 more ticks. Assert final transforms, handle
behavior and lifecycle call counts. Repeat reload without leaked live objects
or stale callbacks; test an incompatible ABI table. M0.1 stays green.

### Gate M0.3 — Vulkan renderer and SAGE·Lab shell

**Entry:** M0.1 and M0.2 pass. Install the external Vulkan tools and dynamic Qt.

**Passed on macOS arm64:** see the [M0.3 report](evidence/M0.3-2026-12-15.md).
Both live SDL3 and Qt6 SAGE·Lab windows passed validation (0 errors, 0 warnings)
and the redesigned SAGE·Lab shell is folded into `main`. Linux/Windows GUI
execution remains separate verification.

- [x] Bring up the SDL3 player **first** using volk, VMA, the pinned Vulkan
  headers and a Vulkan 1.3+ device. Draw a clear and triangle using dynamic
  rendering/Sync2. Make resize, minimized windows, surface loss and orderly
  shutdown explicit. Establish the Reverse-Z convention now.
- [x] Query and enable required feature structs and descriptor limits;
  `descriptorBindingPartiallyBound` and `runtimeDescriptorArray` are required,
  along with the descriptor-type indexing features the shaders use. A Vulkan
  API version alone is insufficient. No silent fallback to another API.
- [x] On portability devices enable instance portability enumeration and its
  instance flag, and device portability subset when advertised. Resolve
  promoted core features by API version, not by assuming the original
  extension names must still be listed. Capture MoltenVK feature/limit facts.
- [x] Choose the Slang or GLSL/glslc SPIR-V route and record the compiler,
  target environment and shader sources. Bind the minimal draw to resources
  extracted from an EnTT `view<Transform, Renderable>()` through AssetPools.
- [x] Build SAGE·Lab using exactly
  `find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)` and reject a
  `Qt6::Widgets` target whose `TYPE` is not `SHARED_LIBRARY`. No QML, Qt Quick
  or GPL-only modules (including those enumerated in SEED).
- [x] Add a `QMainWindow` with Scene Hierarchy, in-memory Asset Registry and
  Log docks through the C11 ABI. The M0 registry view is not a SQLite browser.
- [x] Adopt the engine instance via `QVulkanInstance::setVkInstance()`;
  use a Vulkan-surface `QWindow`, `QWidget::createWindowContainer()` and
  `QVulkanInstance::surfaceForWindow()`. Handle instance/surface lifetimes and
  loader identity deliberately. Share the player renderer; never feed Vulkan
  a raw `winId()` or include private engine headers in the editor.

**Exit:** earlier CTests plus capability, shader and renderer smoke tests pass.
Capture the clear/triangle in both live windows; exercise resize/minimize/
restore/close and inspect Vulkan validation output. Verify Qt shared linkage,
module allowlist and C11-only editor imports; retain test/capture evidence and
redistribution notices. A headless/skipped window test is not a GUI pass.
Where a display/device is unavailable, record it as unverified rather than
claiming M0 complete for that platform.

**M0 report:** commit exact configure/build/CTest/run commands, compiler/STL,
.NET/Qt/shader-tool versions, GPU/driver/features, logs and captures. Separate
Native AOT, JIT/reload, SDL presentation and Qt presentation results. Report
Apple libc++ C++23 and MoltenVK caveats actually encountered. Include macOS,
Linux and Windows commands; commands for unexecuted hosts remain recipes.

## M1 — look-dev showcase: visual polish first

**Scope lock:** no networking, custom fluid solvers or broad subsystem work
until one scene looks finished. Select **one** available scene: Bistro with
its actual asset-license record, a ready Meiro room, or an original bounded
interior. Selection does not restart the Meiro game. Keep the camera route,
scene revision, resolution and quality settings stable for comparisons.

### Prerequisites and implementation order

1. **Ingest and schedule:** minimal glTF 2.0 importer using fastgltf and
   stb_image, with its pinned simdjson/simdutf dependencies. Handle declared
   supported texture/material features and reject unsupported content clearly.
   Add KTX2 only if the selected scene requires it, with a new dependency audit.
   This is direct scene ingestion before M2's cooker. Build a small render-pass
   and Sync2 barrier scheduler (roughly 300–500 LOC target); validate resource
   transitions instead of recreating v1's full graph/RHI framework.
2. **Surface and lighting baseline:** deferred metallic/roughness PBR + IBL,
   grazing-angle roughness behavior and Oren-Nayar diffuse; retain mathematical
   material tests from v1 where they remain applicable. Establish HDR buffers,
   linear-space lighting, material texture conventions and debug views.
3. **Grounding:** GTAO, SSR and screen-space indirect bounce, with stable
   history/reprojection, disocclusion and off-screen miss behavior. Screen-space
   techniques are not a promise of full scene GI or hardware ray tracing.
4. **Atmosphere:** soft-filtered Reverse-Z cascaded shadow maps, then height/
   froxel volumetric fog integrated with scene lighting. Stabilize cascades and
   verify depth comparisons/bias under the chosen projection conventions.
5. **Color and temporal finish:** HDR → AgX or ACES filmic tonemapping, bloom,
   auto-exposure and TAA. Motion vectors, jitter, history resets on resize/
   camera cuts and exposure consistency are part of the effect, not follow-ups.
6. **Live look-dev:** SAGE·Lab shader hot reload through the chosen compiler
   route, with failed compiles retaining the last good pipeline; inspect
   G-buffer, depth, shadows, AO, reflections, bounce, fog and temporal targets.

### M1 acceptance

**Passed on macOS arm64:** see the [M1 acceptance report](evidence/M1-2026-12-15.md).
Linux/Windows execution remains separate qualification.

- [x] The same selected scene renders in player and SAGE·Lab with the full
  bounded stack. Iterate materials/lighting/shaders without restarting the host.
- [x] Retain fixed-camera stills and a moving-camera sequence including rough
  surfaces, grazing highlights, contact, reflective misses, shadow transitions,
  fog and exposure changes. Review temporal stability as well as still images.
- [x] Use named hardware/driver, content and tool revisions. Before acceptance,
  declare a resolution/quality profile, GPU-memory budget and frame-time target
  for that scene; record CPU/GPU p50/p95/p99 and hitches. A 60 Hz desktop target
  is a planning starting point, not an existing performance claim or v1's
  inherited 128 MiB constraint.
- [x] No Vulkan validation hazards, stale pool accesses or regressions in M0
  ABI/managed tests. Preserve raw captures, settings and repeatable commands.
- [x] Record a visual review of the chosen scene as finished, with any remaining
  defects and platform limits explicit. A list of enabled effects alone fails
  the gate. Only then open M2 feature work.

## M2 — gameplay and authoring loop

**Entry:** M1's visual showcase has passed. Build one minimal playable fixture
around it; use MarbleCourse's contracts as reference where useful.

1. **Generated scripts/inspectors:** implement the Roslyn Source Generator
   for script/component/inspector registration with compile-time diagnostics.
   Keep shared gameplay AOT-compatible; drive Qt inspector UI through generated
   metadata and the C11 ABI. No runtime reflection-dependent registration.
2. **Editor asset persistence and cooking:** add SQLite only to SAGE·Lab and
   offline cooker targets. Track source GUIDs, content hashes and dependencies;
   support import/reimport, deterministic cooking and Asset Browser search.
   Export a versioned flat binary manifest; runtime startup populates the GUID
   registry and typed pools without a database or source-asset filesystem scan.
3. **Jolt and C# gameplay:** integrate one Jolt world with EnTT ownership,
   fixed-step order, contacts queued to the scripting thread, and explicit
   body/entity teardown. Define physics/ECS authority, reset of pose and both
   velocities, and interpolation behavior. Add the minimal input/camera actions
   needed to play. Quiesce simulation and callbacks during script reload.
4. **Close the loop:** create/edit scene and script properties, play, reload
   gameplay, stop safely, save/reopen, cook/export and launch a Native AOT
   player using the same game code and data.

**Exit (Passed on macOS arm64 — see [M2 evidence](evidence/M2-2026-12-15.md)):** an author can change an asset and gameplay property in SAGE·Lab,
observe a safe hot reload, and play a packaged scene outside the editor.
Automated checks cover generated registration, deterministic manifest output,
reimport/dependency invalidation, stale handle rejection, physics reset/contact
ordering, and repeated play/stop/reload. Verify the exported player has no
SQLite or Qt dependency and boots without the editor database. Record Native
AOT and development-host results separately. Earlier gates remain green.

## Evidence and change control

Keep acceptance artifacts under `docs/evidence/` once implementation starts.
Each report records the source revision, commands, dependency/tool revisions,
OS, GPU/driver, required features, content hash, test totals and known gaps.
Do not report absent, skipped, fallback or inherited v1 tests as passed.
Sanitizer results and performance captures are separate runs.

The [bootstrap report](BOOTSTRAP.md) preserves the initial import observations;
the [M0.1 report](evidence/M0.1-2026-12-15.md) records native implementation commands.
The [M0.2 report](evidence/M0.2-2026-12-15.md) records managed hosting and reload proof.
The [M0.3 report](evidence/M0.3-2026-12-15.md) records live Vulkan 1.3+ and SAGE·Lab verification.
The [M1 report](evidence/M1-2026-12-15.md) records the qualified Look-Dev showcase, moving-camera review, and timings.
The [M2 report](evidence/M2-2026-12-15.md) records the qualified Roslyn SourceGen, editor-only SQLite cooker, Jolt Physics, Glass Dragon OBJ, and MarbleCourse authoring/export loop.
The [M3 report](evidence/M3-2026-12-15.md) records the qualified BVH viewport picking, GPU selection silhouette outlines, 3D Translate/Rotate/Scale gizmo with undo, and playable Native AOT SDL3 runtime.
The [M4 report](evidence/M4-2026-12-21.md) records the qualified Hillaire physical atmosphere LUTs, symmetric triangular-PDF dithering, cubic Bézier + Double-Reflection RMF spline extrusion, pure C++23 TrueType GPU vector text & 2D SDF overlays, and live SDL3/Qt6 showcases.
No cross-platform engine pass is asserted by this document.
After M2, choose the next work from measured game/authoring needs. The v1
backlog remains available as research; it does not create new SAGE2 milestones,
delivery dates, multiplayer commitments or broad engine-parity claims.
