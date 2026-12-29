# SAGE2 roadmap — vertical slice to AAA open-world engine

**Direction:** [SEED.md](../SEED.md), [ADR 0001](decisions/0001-sage2-architecture.md), [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md), and [notes/thoughts.md](../notes/thoughts.md). **Ratified:** 2026-12-22.
**Current delivery:** Milestones 0 to 7 complete on macOS arm64, and the M8 exit gate passed with follow-ups open (bootstrap, M0.1 C++23 core/C11 ABI, M0.2 dual-mode C# host, M0.3 Vulkan 1.3+ player & redesigned SAGE·Lab Qt6 shell, M1 Laura-inspired Vulkan 1.3+ compute path tracer + Look-Dev showcase, M2 Gameplay & Authoring Loop with Roslyn SourceGen/SQLite AssetDB/Jolt/MarbleCourse, M3 Viewport Ray-Picking, 3D Gizmo, Selection Outlines & Playable Native AOT SDL3 Runtime, M4 Physical Atmosphere LUTs, RMF Spline Geometry & GPU Vector HUD, and M5 Work-Stealing JobSystem, Parallel EnTT Phases, Production Vulkan 1.3+ Render Graph, Hardware GPU Profiler & C11 Telemetry ABI — 50/50 `m03` CTests + 13/13 ASan/UBSan + 13/13 ThreadSanitizer passing; Linux/Windows native host execution pending). M6, M7 and M8 are summarised in the table below.
**Next task:** **M9 — Unified World Field Bus, Reactive Fog, Water & XPBD Cloth/Hair**. The field bus works ([evidence](evidence/M9-FIELD-BUS-2026-12-25.md)); so does the fog volume with ground mist ([evidence](evidence/M9-FOG-VOLUME-2026-12-27.md)). The air grid that lets mist flow around bodies and buildings works too ([evidence](evidence/M9-AIR-GRID-2026-12-27.md)), as do relief on rocks and bloom ([evidence](evidence/M9-ROCK-RELIEF-BLOOM-2026-12-27.md)), and clouds with their shadows ([evidence](evidence/M9-CLOUDS-2026-12-27.md)). The sea ([evidence](evidence/M9-OCEAN-2026-12-27.md)) and rivers with shallow water around the player ([evidence](evidence/M9-SHALLOW-WATER-2026-12-27.md)) work, and so does water thrown up close to the player ([evidence](evidence/M9-NEAR-FIELD-2026-12-28.md)). Banners, curtains and ropes hang in the wind ([evidence](evidence/M9-CLOTH-2026-12-28.md)), river beds hold sorted gravel, boulders and driftwood ([evidence](evidence/M9-RIVER-BEDS-2026-12-28.md)), rivers wind through pools and riffles ([evidence](evidence/M9-RIVER-SHAPE-2026-12-28.md)), and reeds, pondweed, roots and algae grow in and beside them ([evidence](evidence/M9-WATER-PLANTS-2026-12-28.md)). Each water has its own colour, turns brown in floods and where someone wades, and bends the view ([evidence](evidence/M9-WATER-LOOK-2026-12-28.md)). Without ray tracing, calm water mirrors what stands behind it ([evidence](evidence/M9-PLANAR-REFLECTION-2026-12-28.md)). LAB.1 to LAB.3 have passed ([evidence](evidence/LAB.3-2026-12-27.md)). Other work whose entry conditions are met is listed under [work that can run beside M9](#work-that-can-run-beside-m9). Linux and Windows qualification waits for the RTX 2080 Ti test machine. See [M8 acceptance evidence](evidence/M8-2026-12-23.md).

SAGE v1 remains a frozen C99 reference baseline. SAGE2 is a C++23 engine with
C#/.NET 10 gameplay, a pure C11 ABI, exclusive Vulkan 1.3+, and the Qt6 Widgets
SAGE·Lab editor. M0–M4 proved the core architecture, look-dev quality, and
authoring/gameplay loop. M5–M11 expand SAGE2 into an industry-grounded AAA
open-world engine built around *Meiro*'s directional vision (massive multi-biome
vertical worlds, floating islands, GPU-driven geometry streaming, unified
water/atmosphere/cloth/hair/foliage simulation, and toggleable real-time RT GI),
keeping every milestone gated on measurable test, visual, and performance
evidence rather than unchecked feature breadth.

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
| M5 — engine scale, Render Graph, profiler & cross-platform qualification | Passed on macOS arm64, 2026-12-22 *(Linux/Windows host runs pending)* | 50/50 `m03` CTests + 13/13 ASan/UBSan + 13/13 TSan; Chase-Lev work-stealing C++23 `JobSystem` + `EcsPhaseScheduler` (`Authoritative`/`Cosmetic`) + Jolt `Sage2JoltJobSystem` bridge, Vulkan 1.3+ Sync2 `RenderGraph` with VMA transient aliasing, capability-gated async queue probing, `VkPipelineCache`, `StagingRingBuffer`, `DeferredDestructionQueue`, `VK_EXT_device_fault`, `VkQueryPool` hardware GPU pass timestamps, Chrome Trace JSON & C11 `Sage2TelemetryApi` (408-check C11/C# parity, live SDL3 & Qt6 SAGE·Lab Telemetry dock, 0 validation errors/warnings); [report](evidence/M5-2026-12-22.md) |
| M6 — GPU-driven Visibility Buffer, virtualized geometry & micro-displacement | Passed on macOS arm64, 2026-12-22 | Cluster-DAG 64 KiB page cooker, two-pass Hi-Z culling, hybrid visibility buffer, VRAM page eviction, compute micro-displacement, clustered decals; 20M-triangle courtyard; [report](evidence/M6-2026-12-22.md) |
| M7 — toggleable hybrid lighting, shadows, temporal pipeline & RT GI | Passed on macOS arm64, 2026-12-22 *(correction: its cascaded shadow maps were computed but never drawn; see the M8 report)* | 70/70 CTests; clustered lights, GTAO/SSGI/SSR/DDGI with RT off, compute-BVH shadows, reflections and GI with RT on, SVGF, TAA, ACEScg, path-tracer reference; [report](evidence/M7-2026-12-22.md) |
| M8 — 64-bit large-world 3D partition, async I/O & biome PCG | Exit gate passed on macOS arm64, 2026-12-23; follow-ups open | 101/101 CTests, 22/22 ASan/UBSan, 22/22 TSan; 10.6 km flight across five biomes, streaming p99 0.73 ms, no hitches, 2,270 of 2,600 pages; [report](evidence/M8-2026-12-23.md). ReShade FX added alongside; [report](evidence/RESHADE-FX-2026-12-23.md). Open-world look Phase 1 done, 102/102, 23/23, 23/23; [report](evidence/OPEN-WORLD-LOOK-2026-12-23.md). Phase 2 done, 103/103, 24/24, 24/24; [report](evidence/OPEN-WORLD-LOOK-PHASE2-2026-12-24.md) |
| M9 — unified world field bus, reactive fog, 3-tier water & XPBD cloth/hair | In progress; field bus, fog volume, air grid, rock relief, bloom, clouds, sea, shallow water, a first near field of it, cloth, river beds, winding rivers, water plants, and water with its own colour done on macOS arm64, 2026-12-28 | Shared 3D Wind/Velocity & Surface Wetness/Snow clipmaps, Temporal Froxel fog + local GPU Eulerian velocity advection + volumetric clouds, 3-tier water (FFT Ocean + GPU SWE shoreline + proximity-activated GPU FLIP bubble), GPU XPBD cloth & strand hair + Marschner/sheen shading. Field bus: 114/114 CTests, 28/28 ASan/UBSan, 28/28 TSan; [report](evidence/M9-FIELD-BUS-2026-12-25.md). Fog volume: [report](evidence/M9-FOG-VOLUME-2026-12-27.md). Air grid: [report](evidence/M9-AIR-GRID-2026-12-27.md). Clouds: [report](evidence/M9-CLOUDS-2026-12-27.md). Sea: [report](evidence/M9-OCEAN-2026-12-27.md). Rivers and shallow water: [report](evidence/M9-SHALLOW-WATER-2026-12-27.md). Spray: [report](evidence/M9-NEAR-FIELD-2026-12-28.md). Cloth: [report](evidence/M9-CLOTH-2026-12-28.md). River beds: [report](evidence/M9-RIVER-BEDS-2026-12-28.md). Winding rivers: [report](evidence/M9-RIVER-SHAPE-2026-12-28.md). Water plants: [report](evidence/M9-WATER-PLANTS-2026-12-28.md). Water colour, mud and the bent view: [report](evidence/M9-WATER-LOOK-2026-12-28.md) |
| M10 — gameplay foundation, characters, animation, spatial audio, GPU VFX & 3D crowd AI | Planned; gates M10.1–M10.6 | Crash reporter, console and input map; character controller, volumes and spatial queries; GPU skeletal skinning + IK + Motion Matching + Jolt active ragdoll; spatial 3D audio + occlusion + FDN reverb + stems; modular GPU compute VFX, render-to-texture and HDR output; tiled + 3D volumetric navmesh, perception & tiered crowd/battlefield LOD |
| M11 — production authoring scale, DDC, prefabs, saves, in-game UI, DCC & packaging | Planned; gates M11.1–M11.8 | Content-addressed DDC and `sage2_cli`, nested prefabs/variants + One-File-Per-Actor world layering in SAGE·Lab, versioned atomic saves and travel, in-game UI and localization, OpenUSD/Alembic/Blender live-link, project export to a finished application, installers for each platform, offline PSO precompile manifests & zero-stutter Native AOT release |
| [M12 — living world](#m12--living-world-growth-farming-wildlife-and-disasters) | Planned; gates M12.1–M12.3 | Seasons, plants with a lifecycle and farming; fish, insects, birds and land animals; floods, storms, landslides, fire and earthquakes |
| [TER — landforms](#ter--landforms) (runs beside M9 and M10) | Planned; TER.1 may start any time | Control maps, curves and warping; erosion finer than 8 m; caves and overhangs in the terrain |
| LAB — SAGE·Lab workbench (runs beside M9–M11) | In progress; LAB.1 ([report](evidence/LAB.1-2026-12-25.md)), LAB.2 ([report](evidence/LAB.2-2026-12-25.md)) and LAB.3 ([report](evidence/LAB.3-2026-12-27.md)) passed on macOS arm64, 2026-12-27 | Gates LAB.1–LAB.18: standalone project format, C# metadata bridge, language server, code editor, project wizard and templates, 2D support, version control, Radicle, C# and C++ debugging, media tools, user-project build providers, virtual devices, play while editing, move timeline, practice mode, stage editor and control by outside programs |
| [CPU render workers](#cpu-render-workers) | Planned, CPU.0–CPU.3 | Headless Vulkan rendering with VROOOM, multicore scheduling, image checks and restartable jobs |
| [Shared multiplayer](#net--shared-multiplayer) | NET.0 and NET.1 passed locally on macOS arm64. NET.2–NET.5 planned | Optional Tubular module, deterministic simulated link, SAGE and SAGE2 bindings, local discovery, peer and dedicated play. Crunch is conditional. |
| [QA — checks that miss less](#qa--checks-that-miss-less) | QA.3 in progress, 3 of 9 lines on the Mac; QA.1 and QA.2 planned | An unexpected error fails any test, small picture faults are caught, no test without a label, no editor code inside the player, one format for timings; a developer mode that collects evidence on any machine; barriers and memory proven on graphics cards of their own |
| [MAC — Vulkan drivers on the Mac](#mac--vulkan-drivers-on-the-mac) | Planned, MAC.1–MAC.3 | KosmicKrisp beside MoltenVK, then as the default on Apple silicon if the evidence allows it |
| OPT — optional modules | Not scheduled; OPT.1–OPT.2 | Portals, mirrors and 3D skyboxes; royalty-free video playback |

**Independent game.** [NOISE COMPLAINT](../projects/NoiseComplaint/ROADMAP.md) owns its own release sequence and acceptance evidence. Its offline road and driving work can start immediately. Its network milestones consume the library gates below. No engine milestone depends on shipping the game.

### Key point of interest: what a Mac cannot show

**Every "Passed on macOS arm64" in this file leaves three things open: Vulkan barriers, reuse of memory, and the way to video memory.** SAGE2 has so far only run on Apple silicon, which forgives mistakes there that a graphics card from NVIDIA or AMD does not.

| Apple silicon | A separate graphics card | What we know of SAGE2, 2026-12-28 |
| --- | --- | --- |
| Metal can track resources by itself and wait where Vulkan code forgot to | A missing barrier gives wrong pictures, flicker or a lost device, often only on some cards | **One such mistake was found and fixed.** When a short-lived resource took over the memory of another, the render graph did not wait for the last use. The Mac showed nothing. It lay dormant: the frames that were looked at reuse no memory ([report](evidence/QA.3-SYNC-2026-12-28.md)) |
| | | Synchronization validation is now on in every GPU test. Until 2026-12-28 it was missing in fourteen of them, and seven of those had no validation at all. Switched on, it found nothing further |
| Processor and GPU share one memory. KosmicKrisp offers a single type of it | Video memory is separate. What lies in system memory is read over PCIe | The visibility buffer's instance, cluster and page tables are written in place by the processor and read by the GPU every frame. Free here, perhaps slow there |
| Some 18 GB may be used as video memory | 8 to 12 GB are common, 11 GB on the RTX 2080 Ti | Nothing asks for the memory budget. The engine knows what it has allocated, not what is left |
| One queue family | Extra queues for compute and for copying | SAGE2 opens such queues and sends nothing to them. No code hands a resource from one to another |

Gate [QA.3](#gate-qa3--explicit-vulkan-on-discrete-cards) covers this. Its first half needs only the Mac and should be done **before more GPU passes are added**; its second half waits for the test machine. Windows and Linux builds are not exported ([M11.6](#gate-m116--project-export-includes-p15)) before it has passed. MoltenVK is not a way out either: Khronos has deprecated it, see [MAC](#mac--vulkan-drivers-on-the-mac).

### Work that can run beside M9

The rest of M9's reactive fog stays first. The items below have met their entry conditions and touch none of its code. The three probes are small on purpose: each decides whether the rest of its track is worth building.

| Item | Kind | What it settles |
| --- | --- | --- |
| [LAB.4](#gate-lab4--code-editor-and-savebuildreload) | Next LAB gate | Code editor on the LAB.3 language server client |
| [M10.1](#gate-m101--crash-reporter-console-and-input-map-p1-p2) crash reporter | Early part of an M10 gate | Usable reports from every later test run |
| [QA.1](#gate-qa1--errors-pictures-labels-and-symbols) | Test tools | Whether today's tests pass over errors that nobody looked for |
| [QA.2](#gate-qa2--developer-mode-and-evidence-runs) | Test tools | How SAGE2 holds up in long runs, on machines and drivers that a working session does not reach |
| [QA.3](#gate-qa3--explicit-vulkan-on-discrete-cards), first half | Correctness | Which barrier and memory mistakes the Mac has hidden so far. One was found and is fixed |
| [MAC.1](#gate-mac1--either-driver) | Driver | Whether SAGE2 runs on KosmicKrisp, now that Khronos has deprecated MoltenVK |
| [CPU.0](#cpu-render-workers) | Probe, needs a Linux host | Whether VROOOM can draw one correct SAGE2 frame. No queue is built before this passes |
| [LAB.12](#gate-lab12--user-project-build-providers) step B0 | Probe | One build plan shared by SAGE·Lab and `sage2_cli`, with today's .NET builds unchanged |
| [LAB.13](#gate-lab13--virtual-device-manager) step D0 | Probe | Whether a disposable guest starts, stops and recovers reliably |
| [Geometry report trial](#reference-experiments-with-adoption-criteria) | Host tool trial | Whether the report catches real asset defects before M11.1 depends on it |
| [NET.2](#net2--local-play-and-discovery) | Tubular work | Live LAN play on top of the simulated link |
| [TER.1](#gate-ter1--shapes) | Terrain | Whether better large shapes alone lift the mountains, before finer erosion is built |

Keep all prior CTest and sanitizer gates green as M5–M11 advance. The
bootstrap's `bootstrap.*` tests only check repository provenance and source
integrity and never satisfy engine milestone gates.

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
| v1 M0 frame pacing; M1 HAL, allocator/VFS/jobs; M32 scheduling | Adapt fixed-tick, interpolation, timing and dependency-scheduling lessons; SDL3 desktop host. Build a work-stealing C++23 job system with parallel EnTT phases | M0/M2 lifecycle; **M5** work-stealing job system & parallel ECS |
| v1 ECS and M32 access/commands | Replace the custom C99 ECS with `entt::basic_registry<std::uint64_t>` + deferred structural command buffers and explicit read/write phases | M0.1 core; **M5** parallel phase scheduling |
| v1 M2 multi-backend RHI, M4 renderer; G-track | Replace with exclusive Vulkan 1.3+ (volk/VMA, Dynamic Rendering, Sync2, Bindless, BDA). No GL/GLES, native Metal, CUDA or backend-vtable tax; adopt G-track multi-queue/PSO/upload discipline directly on Vulkan | M0.3/M1 baseline; **M5** Render Graph & async queues; **M6–M7** hybrid GPU-driven pipeline |
| v1 M3/M3.5 packs, M34 reproducible cooking; I-track | Keep stable GUIDs, hash/dependency graphs and locality-ordered streaming lessons. Load-time GUID map + typed pools; OS-native async I/O (`io_uring`/`IoRing`) + content-addressed DDC | M0.1/M2 baseline; **M8** async I/O & streaming pages; **M11** shared DDC |
| v1 M5 sky/weather; M8.5/M13 RT; M14–M18 materials; M21–M25 cinematic rendering; M46–M47 lighting/materials | M4 delivered Hillaire physical sky/aerial LUTs; M1 compute path tracer serves as the Look-Dev Reference Oracle. Adopt temporal motion vectors/TAAU, VSM/CSM, clustered lights/decals, toggleable RT-OFF/RT-ON GI & reflections, and ACEScg/OCIO color calibration | M1/M4 shipped; **M6** clustered decals/micro-displacement; **M7** toggleable hybrid lighting & RT GI; **M9** reactive froxel fog & volumetric clouds |
| v1 M6 physics/vehicles; M19 collision research | Use Jolt v5.7.0 (`JPH_DOUBLE_PRECISION` in M8) as the single physics foundation; adapt contact delivery, fixed-tick determinism, and active-ragdoll/buoyancy coupling. [ADR 0003](decisions/0003-jolt-and-atomics.md) keeps Jolt and lists ideas to take from Atomics | M2 rigid-body baseline; **M8** LWC physics; **M9** fluid/cloth colliders; **M10** active ragdoll |
| v1 M7 animation/ragdolls; M40–M41 character production | Build GPU skeletal skinning (with skinned motion vectors), IK, Motion Matching, retargeting, active ragdolls and facial blendshapes natively in C++23/Vulkan | **M10** characters & animation |
| v1 M8 audio/radio; M50 audio production | Build streaming 3D spatial audio, Jolt raycast occlusion, FDN reverb zones, adaptive stems and authorable DSP graphs | **M10.4** spatial audio & acoustics |
| v1 M9 streaming/terrain; M10 AI; M43–M45 and M49 production scale | Adopt and modernize for *Meiro*: 64-bit LWC + 3D World Partition (supporting floating islands), GPU-driven Cluster-DAG virtualized geometry + VRAM eviction, hybrid terrain/overhangs, biome PCG, and 3D volumetric nav + tiered crowd LOD | **M6** virtualized geometry; **M8** 3D World Partition & biome PCG; **M10** 3D nav & crowd AI |
| v1 M11/M36 Waka/custom VM, bindings/graphs; retained UI/React-Lua; Ω UI work | Replaced by C#/.NET 10 (CoreCLR hot-reload + Native AOT shipping) + Roslyn SourceGen behind C11 ABI; M4 GPU vector text & 2D SDF overlays form the runtime HUD/UI foundation | M0.2/M2/M4 shipped; no Waka or React-Lua carryover |
| v1 M12 VFX/destruction; M20/M20.5 Vibrant volumes; M26–M30 fluid solvers; M42/M48 authoring | Port proven numerical foundations (conservative SWE + particle exchange, Narrow-Band FLIP/PBF, Eulerian advection + curl noise, XPBD cloth/hair) directly to Vulkan compute behind the Unified World Field Bus | **M9** 3-tier water, reactive fog & XPBD cloth/hair; **M10** GPU compute VFX |
| v1 M31 diagnostics/qualification | Retain honest evidence, sanitization, and hardware-scoped qualification; add CPU/GPU timestamp profiler, VMA/residency telemetry and frame-pacing regression gates | Every gate; **M5** full profiler & cross-platform CI |
| v1 M33 graph and GPU lifetime contracts | Evolve M1's 3-pass `Sync2Scheduler` into a full Vulkan 1.3+ Render Graph with transient VMA aliasing, indirect args, cross-frame Hi-Z/history tracking and async compute/transfer | **M5** Render Graph |
| v1 M35 scenes/saves; S3/S4 identities/hierarchy/reflection | Persistent 128-bit GUIDs, nested prefabs/variants, One-File-Per-Actor world layering, versioned atomic saves, and explicit authority metadata tags | M2 baseline; **M8** persistent world IDs; **M11** prefabs, OFPA & atomic saves |
| v1 M38–M39/M58 networking/services | Preserve authoritative and cosmetic separation, streaming foci, GUID authority tags and command frames. Games can opt into the [separate Tubular track](#net--shared-multiplayer). | No engine networking stack in M5–M11. Review engine replication after M11 against measured game needs. |
| v1 M51 UI/localization, M52 cinematics/capture; D/C-tracks | Extend M4 GPU vector text/SDF as needed; add host-only OpenUSD/Alembic/Blender live-link interchange and offline PSO precompile manifests | **M11.3** in-game UI, localization and camera rails; **M11.5** DCC interchange; **M11.8** PSO manifests |
| v1 S0–S7, old Lab/Mochibu E0–E9, M53 authoring | Replaced by Qt6 Widgets SAGE·Lab strictly behind the C11 ABI; grow into world partition, biome PCG, prefab, look-dev and profiler tools | M0.3/M1–M4 shipped; **M5–M11** companion SAGE·Lab views; **LAB** track for projects, code, version control and debugging |
| v1 M54/M59 platform/console and KUMO/RK3588/128 MiB profile | Active M5–M11 design center is desktop Vulkan 1.3+ (Linux/Windows discrete GPUs + Apple Silicon dev parity). **KUMO lies dormant for now:** v1's 128 MiB cap was solely a first-light constraint for KUMO's immature GPU/framebuffer stack and is not baked into SAGE2's desktop architecture; KUMO will be revived later against a mature spec as a scaled quality/residency profile | **M5** Linux/Windows desktop qualification; future KUMO revival track when driver/FB stack matures |
| v1 M55 packaging, M56 SDK, M57 production qualification | Carry provenance, notices, offline PSO manifests and standalone Native AOT packaged-run discipline into every gate. Of v1 M55, delta patches and automatic updates are not planned yet | **M11.6** project export; **M11.7** installers; **M11.8** zero-stutter release |
| v1 M60 XR/Web/2D/virtual production | XR, Web and virtual production stay out of active scope. 2D is in scope, with SAGE v1 as its upstream (see [2D development](#2d-development-sage-v1-is-upstream)) | **LAB.6** for 2D; the rest is a separate product decision |
| Meiro reference game | Evolved per [notes/thoughts.md](../notes/thoughts.md) from v1's single-district night driver into a massive, vertical, multi-biome open-world showcase driving M5–M11 | Pulls and validates **M5–M11** acceptance fixtures |

### 2D development: SAGE v1 is upstream

Decided by the project owner, 2026-12-25. New 2D features are developed in [SAGE v1](https://github.com/crux161/sage), and SAGE2 takes them from there and upgrades them. SAGE v1 is to SAGE2 what CentOS Stream is to its downstream: work lands there first.

- **Stays the same:** `legacy/sage` is a pinned, read-only copy. Nobody edits it here, and the default build never needs it.
- **To take new 2D work:** move the pin on purpose, in its own commit, together with [sage1-baseline.json](migration/sage1-baseline.json), which the bootstrap check compares. Then port the change and its tests, naming the v1 commit it came from.
- **Belongs to SAGE2:** what connects 2D to this engine, such as the Vulkan sprite pass, the orthographic camera, the C11 ABI, the C# API, templates and editor pages.
- **Porting means rewriting** for C++23, Slang or C#. V1's C99 runtime, Waka scripts and second renderer are not linked. A 2D bug that also exists in v1 is fixed there first.

### SAGE v1 code to review first

V1 already has working versions of several planned parts. Each gate below starts by reading them and records what it ported, what it only used as a test reference, and what it left behind. V1's own code is Apache-2.0; check each asset's origin separately.

| V1 source | Contents | Gate |
| --- | --- | --- |
| `vendor/waka/tools/waka_player.c` | Small 2D player: tile maps, tile collision with sliding, overlap events, camera kept inside the map, sprite frames | LAB.6 |
| `vendor/waka/tools/waka_pack_tool.cpp` | Tile map and entity packing | LAB.6 |
| `shaders/sage_sprite.*`, `examples/sdl3_demo.cpp` | Pixel-art sprites, atlas frames, flipping | LAB.6 |
| `src/sage_author_vector.c` | Bézier paths, fill and stroke, polygon operations | LAB.6 |
| `src/sage_character.c` | Character controller with steps, slopes and moving platforms | M10.2 |
| `src/sage_audio.c` | Mixer with streaming, occlusion, reverb and stems on the beat | M10.4 |
| `src/sage_nav.c` | Navmesh baking, path search and smoothing | M10.6 |
| `src/sage_save.c`, `src/sage_save_file.c` | Versioned saves with migration | M11.2 |
| `src/sage_ui.c`, `src/sage_seq.c` | Retained UI with flexible layout and focus; timeline with camera, audio and event tracks | M11.3 |
| `src/sage_player_main.c`, `src/sage_pack_lib.cpp` | Standalone player start-up; pack builder | M11.6 |

V1's engineering discipline survives: explicit ownership, bounded memory/frame
budgets, representative fixtures, license provenance, and honest evidence.
Its C99-only runtime, custom ECS, multi-backend portability ladder, custom
scripting stack, and early KUMO 128 MiB bring-up cap do not constrain SAGE2.
[ADR 0001](decisions/0001-sage2-architecture.md) and
[ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md) define the binding
architecture contracts.

## Architectural commitments

| Concern | Contract |
| --- | --- |
| Engine | C++23, standard headers/PCH, no modules; engine-private no-exceptions/no-RTTI options; `std::expected` for recoverable errors; work-stealing job system (M5) |
| Scene & LWC | EnTT 64-bit registry; C++ owns entities, transforms, renderables, cameras, lights; 64-bit Large-World Coordinates (`double`/sector + `JPH_DOUBLE_PRECISION`) converted to camera-relative `float32` for GPU upload (M8) |
| Assets | Editor SQLite/DDC/cooking → flat manifest & 64 KiB streaming pages → load-time GUID map → contiguous typed generational pools & bounded VRAM page pools. Runtime never links SQLite |
| Handles | Asset `uint64_t`: bits 0–23 slot, 24–55 generation, 56–63 type. Validate type/generation/bounds; stale and wrong-type accesses fail. Persistent 128-bit GUIDs are durable; handles are process/world-local |
| Public waist | `include/sage2/sage2_abi.h` (+ modular `sage2_*_abi.h`), strict C11 PODs, versioned/sized function tables, explicit status/Cdecl/ownership; no C++/Qt/STL types crossing |
| Gameplay | One C# (.NET 10) game implementation; CoreCLR/hostfxr + collectible ALC for development, Native AOT for shipping. Explicit Cdecl, layout checks, and command-frame input seams for future co-op |
| Rendering | Vulkan 1.3+ exclusively; volk/VMA; Dynamic Rendering + Sync2 + Bindless + BDA; Reverse-Z near=1/far=0, clear=0, `GREATER_OR_EQUAL`. Primary runtime shifts in M6–M7 to GPU-Driven Visibility Buffer + Toggleable Hybrid Lighting (`RT_OFF` / `RT_ON`); M1 compute path tracer retained as `REFERENCE_PT` Look-Dev Oracle |
| Geometry & Displacement | Offline `meshoptimizer` Cluster-DAG 64 KiB pages, Two-Pass GPU Hi-Z culling, HW + Compute micro-triangle Visibility Buffer, GPU residency feedback & VRAM page eviction, adaptive compute micro-displacement (no fixed-function `TCS`/`TES` tessellation in core pipeline) |
| Unified World Sim | Shared GPU 3D Wind/Velocity & Surface Wetness/Snow clipmaps coupling temporal froxel fog + local fluid advection, 3-tier proximity-activated water, GPU XPBD cloth/hair, reactive foliage, and PBR/physics/audio responses (M9) |
| Co-Op Readiness | Authoritative gameplay simulation strictly separated from cosmetic client-local GPU simulation; multi-source streaming foci; persistent GUID authority tags; no engine networking stack built in M5–M11. Optional game-side providers use the NET track |
| Target Hardware | Active M5–M11 design center: Desktop Vulkan 1.3+ (Linux/Windows discrete GPUs + Apple Silicon for development, which [cannot show everything](#key-point-of-interest-what-a-mac-cannot-show)). KUMO lies dormant until its GPU/framebuffer stack matures beyond v1's 128 MiB bring-up cap |
| Shader tools | Slang (`slangc` + `spirv-val --target-env vulkan1.3`) as primary compilation & hot-reload path; offline PSO precompile manifests in M11 |
| Editor | MPL-2.0, dynamically linked Qt6 Core/Gui/Widgets only; engine access strictly through C11; adopted `QVulkanInstance`/`surfaceForWindow()`. Language servers, debuggers, version control and media tools run as separate processes and are never linked. QScintilla (GPLv3) is banned |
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

## M3 — Viewport Picking, 3D Gizmo, Selection Outlines & Playable Native AOT Runtime *(Complete on macOS arm64)*

**Passed on macOS arm64 (33/33 CTests):** see [M3 evidence](evidence/M3-2026-12-15.md).
Delivered `include/sage2/sage2_viewport_abi.h` (`Sage2ViewportApi`), zero-readback CPU SAH BVH ray-picking, GPU amber silhouette selection outlines, analytical post-tonemap 3D Translate/Rotate/Scale gizmos with `QUndoStack` drag undo in SAGE·Lab, and the standalone Native AOT SDL3 playable MarbleCourse runtime (zero CoreCLR, SQLite, or Qt).

## M4 — Physical Atmosphere LUTs, RMF Spline Geometry & GPU Vector HUD *(Complete on macOS arm64)*

**Passed on macOS arm64 (45/45 CTests + 11/11 ASan/UBSan):** see [M4 evidence](evidence/M4-2026-12-21.md).
Delivered `Sage2AtmosphereApi` (Hillaire Transmittance, Sky-View, and 32³ Aerial Perspective LUTs + triangular-PDF IGN dithering), `Sage2SplineApi` (piecewise cubic Bézier + Double-Reflection RMF road/tube extrusion into `AssetPool`/BVH), and `Sage2OverlayApi` (pure C++23 TrueType SFNT parser + 3× supersampled GPU quadratic Bézier text & 2D SDF overlays) across live SDL3 and Qt6 SAGE·Lab showcases.

---

## Post-M4 AAA Engine Roadmap (M5–M12)

Ratified 2026-12-22 to bridge SAGE2 from its completed vertical slice (M0–M4)
to the massive, vertical, multi-biome open-world architecture required by
*Meiro* ([notes/thoughts.md](../notes/thoughts.md)) and specified in
[ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md).

**Sequencing & qualification rules (inherited by every milestone M5–M12):**
- Every milestone extends the C11 ABI (`include/sage2/sage2_*_abi.h`) with matching C# layout parity checks (`m02.abi-parity`), retains private engine `-fno-exceptions -fno-rtti`, keeps SQLite/Qt out of the shipping player, and stays compatible with Native AOT shipping builds.
- Every milestone preserves the four future co-op architectural seams defined in [ADR 0002 §6](decisions/0002-hybrid-gpu-driven-architecture.md#6-architectural-seams-preserved-for-future-online-co-op): authoritative vs. cosmetic simulation separation, multi-source streaming foci, persistent 128-bit GUID authority metadata, and command-frame C# input.
- M10, M11 and M12 are split into gates. A gate is promoted only on its own evidence, and the milestone passes when all its gates and its closing exit pass.
- Every milestone publishes reproducible captures, per-pass GPU/CPU timings (`p50`/`p95`/`p99` + hitch counts), peak RAM/VRAM, and named hardware/driver metadata under `docs/evidence/`.

### M5 — Engine Scale, Production Render Graph, Profiler & Cross-Platform Qualification

**Goal:** Establish the multi-threaded CPU, multi-queue Vulkan 1.3+ GPU, and observability spine required before GPU-driven geometry and large-world streaming land.

1. **Work-stealing C++23 job system & parallel ECS (`engine/src/core/jobs.*`):**
   - Lock-free / work-stealing task scheduler with priorities, DAG dependencies, cancellation, bounded queues, and main-thread work budgets.
   - Declared read/write phase execution over `entt::basic_registry<std::uint64_t>` with deferred structural command buffers; wire Jolt's job system into the shared worker pool.
2. **Production Vulkan 1.3+ Render Graph (`engine/src/render/render_graph.*`):**
   - Replace M1's 3-pass `Sync2Scheduler` with a full DAG Render Graph: automatic RAW/WAR/WAW `Sync2` barrier & layout derivation, transient VMA resource aliasing across non-overlapping lifetimes, explicit cross-frame persistent history/Hi-Z handles, compute-written indirect argument resources, and capability-gated async compute & DMA transfer queues.
   - Add bounded staging ring buffers (zero frame-thread allocation/waits on uploads), deferred fence-tracked GPU destruction, `VkPipelineCache` persistence, and `VK_EXT_device_fault` breadcrumb diagnostics.
3. **Observability & performance obsession:**
   - Correlated CPU/GPU/job/memory profiler (hardware Vulkan timestamp queries per Render Graph pass, VMA heap residency telemetry, frame-pacing `p50`/`p95`/`p99` & hitch tracker) exposed to a live SAGE·Lab Telemetry dock through the C11 ABI.
4. **Linux & Windows Vulkan qualification:**
   - Execute and record full CTest, sanitizer, SDL3 player, and Qt6 SAGE·Lab verification on Linux x86-64 (Vulkan 1.3+) and Windows x64 alongside macOS arm64.

**Exit:** Mixed raster/compute/async-upload Render Graph fixture matches single-pass reference with zero Vulkan validation/sync hazards; parallel ECS + Jolt stress benchmark publishes core-count scaling and passes ASan/UBSan/TSan; live profiler reports per-pass GPU timestamps and VMA residency; macOS + Linux/Windows evidence recorded.

### M6 — GPU-Driven Visibility Buffer, Virtualized Geometry & Micro-Displacement

**Goal:** Fulfill *Meiro*'s polygon-density, vertical architecture, and VRAM vertex-eviction goals ([notes/thoughts.md](../notes/thoughts.md) §2 & §5) without fixed-function `TCS`/`TES` tessellation bottlenecks.

**Passed on macOS arm64 (62/62 `m03` CTests + 14/14 ASan/UBSan + 14/14 ThreadSanitizer):** see [M6 evidence](evidence/M6-2026-12-22.md) and [captured courtyard renders](evidence/m6-media/m6_courtyard_lit.png). Delivered pure C++23 `-fno-exceptions -fno-rtti` Cluster-DAG meshlet cooker (`<= 64v / <= 124t`, QEM monotonic DAG, deterministic 64 KiB pages + `.sage2dag`), 9 Vulkan 1.3+ Slang shaders (zero `TCS`/`TES`), Two-Pass Reverse-Z Hi-Z culling + `LOAD_OP_LOAD` continuation, Hybrid HW Dynamic Rendering + lock-free 32-bit atomic Compute SW micro-triangle rasterizer with adaptive micro-displacement, bounded 64 KiB VRAM page pool with active cold/LRU eviction ("deleting vertices") + multi-source co-op streaming foci, companion SVT LRU tile cache, salvaged legacy SAGE M25 `16×9×24` clustered projected PBR decals, and strict C11 `Sage2VisBufApi` / C# parity across SDL3 Player (`10.45 ms` GPU p50) and Qt6 SAGE·Lab (`5.87 ms` GPU p50) on a 20,011,488-triangle vertical Asian pagoda courtyard showcase (0 Vulkan validation errors/warnings; Linux/Windows native host runs pending).

1. **Offline Cluster-DAG & 64 KiB Page Cooker (`engine/src/render/cluster_dag.*`):**
   - [x] Partition meshes into meshlets (≤ 64 verts / ≤ 124 tris), build monotonic screen-space-error QEM simplification DAGs with backface cones, pack clusters into fixed 64 KiB streaming pages, and bake landmark Root HLODs (pure C++23 with zero external vendor churn).
2. **Two-Pass GPU-Driven Hi-Z Culling & Visibility Buffer (`shaders/visbuf_*.slang`, `engine/src/render/visbuf_pipeline.*`):**
   - [x] Maintain persistent GPU scene/instance/cluster tables and bindless descriptors inside the M5 Sync2 `RenderGraph`.
   - [x] Pass 1 compute frustum/cone/previous-Hi-Z culling → draw visible clusters → 10-mip Reverse-Z Hi-Z pyramid downsample → Pass 2 disoccluded cluster culling with `LOAD_OP_LOAD` continuation (zero occlusion pop-in).
   - [x] 64-bit `(depth, vis_id)` arbitration combining hardware Dynamic Rendering (`vkCmdDrawIndirect`) with a lock-free **compute software rasterizer** for sub-pixel micro-triangles, followed by deferred PBR shading.
3. **GPU Residency Feedback & Active VRAM Eviction ("Deleting Vertices") (`engine/src/render/vram_streamer.hpp`):**
   - [x] GPU shaders record requested cluster pages into a compact feedback buffer; a bounded VRAM geometry page pool **evicts cold/occluded high-detail pages** (retaining only pinned Root HLODs) and streams demanded pages back via M5's `StagingRingBuffer`, preserving multi-source streaming foci (`set_streaming_foci`).
   - [x] Companion **Virtual Texture (SVT)** page-table feedback and LRU tile cache.
4. **Adaptive Compute Micro-Displacement & Surface Detail:**
   - [x] Screen-space adaptive compute micro-displacement on close-range visible clusters (zero `TCS`/`TES`), layered triplanar/vertex material blending, and single-pass **clustered projected PBR decals** (salvaged from legacy SAGE M25).

**Exit:** A 20M+ polygon vertical Asian-inspired courtyard/tower showcase renders at ≥ 60 FPS on desktop Vulkan 1.3+ within a fixed VRAM geometry/texture page budget, proving active page eviction/re-streaming during camera traversal, zero occlusion pop-in, and zero fixed-function tessellation shaders in the core pipeline.

### M7 — Toggleable Hybrid Lighting, Shadows, Temporal Pipeline & RT GI

**Passed on macOS arm64:** see the [M7 report](evidence/M7-2026-12-22.md). Linux/Windows native host runs (including hardware `VK_KHR_ray_query` RTU qualification) remain pending.

**Goal:** Deliver real-time lighting with a live **`RT OFF ↔ RT ON`** toggle ([notes/thoughts.md](../notes/thoughts.md) §6) validated against M1's compute path tracer.

1. **Direct Lighting & Shadows (Shared Baseline):**
   - [x] Stabilized texel-snapped 3-cascade Reverse-Z CSM (`build_csm_cascades`) plus a **`16×9×24` log-Z Clustered Many-Light Grid** supporting up to 256 dynamic lanterns, torches, and flickering fire-area lights.
2. **Temporal Foundation & Physical Camera:**
   - [x] Per-pixel **2D Motion Vectors**, Halton `(2, 3)` jittered **TAA / TAAU** (exposure-aware YCoCg variance clipping + 5-tap Catmull-Rom history + neighborhood-limited sharpening), dynamic resolution scaling, and optional physical DoF & per-pixel motion blur (`shaders/lighting_taa.slang`).
3. **RT-OFF Indirect Lighting Tier (`SAGE2_RENDER_MODE_HYBRID_RT_OFF`):**
   - [x] Ground-Truth Ambient Occlusion (**GTAO**), Screen-Space GI (**SSGI**), Hi-Z **SSR**, and **DDGI L1 SH + Chebyshev Octahedral Visibility Probes** (salvaged from legacy SAGE M24, `12×6×12` volume rejecting wall light-leaking).
4. **RT-ON Hardware/Compute RT Upgrade (`SAGE2_RENDER_MODE_HYBRID_RT_ON`):**
   - [x] Runtime-toggleable `VK_KHR_acceleration_structure` + `VK_KHR_ray_query` probing with full GPU Compute SAH Proxy BVH ray tracing on all Vulkan 1.3+ GPUs (zero GPU reallocations on live toggle, `rt_switch_reallocs == 0`), upgrading:
     - [x] Ray-traced soft fire & sun area shadows;
     - [x] Ray-traced glossy reflections on rain-slicked courtyard flagstones, puddles, and architecture;
     - [x] Multi-bounce dynamic GI reconstructed via a **lobe-demodulated SVGF spatiotemporal + 3-pass à-trous denoiser** (salvaged from legacy SAGE M8.5/M18).
5. **Color-Managed Look-Dev & Reference Validation:**
   - [x] End-to-end **ACEScg (AP1)** working color space calibration, live **PBR albedo/roughness range validator** overlay in SAGE·Lab (`Sage2LightingApi`), and automated PSNR/SSIM regression oracle comparing `RT_OFF` and `RT_ON` against `SAGE2_RENDER_MODE_REFERENCE_PT` (M1 compute path tracer).

**Exit:** Firelit rain-slicked courtyard showcase switches live between `RT_OFF`, `RT_ON`, and `REFERENCE_PT` with zero reallocations or validation hazards, demonstrating dramatic visual gains on firelight, wet reflections, and indirect bounce when `RT_ON` is enabled while maintaining full playable real-time lighting with `RT_OFF`.

### M8 — 64-Bit Large-World 3D Partition, Async I/O & Biome PCG

**Goal:** Enable multi-kilometer, multi-biome open worlds with **floating islands**, vertical cities, and artistic cohesion ([notes/thoughts.md](../notes/thoughts.md) §0–§2).

1. **64-Bit Large-World Coordinates (LWC):**
   - [x] 64-bit scene transforms, streaming bounds, ray queries and Jolt (`JPH_DOUBLE_PRECISION`); GPU matrices, motion vectors and lighting stay in camera-relative `float32`.
   - [x] 64-bit viewport picking and gizmos.
2. **3D World Partition & Multi-Source Async Streaming:**
   - [x] Terrain quadtree plus 3D cells (floating islands, overhangs, city tiers) with a list of streaming foci, co-op ready.
   - [x] Locality-ordered 64 KiB LZ4 chunks read by worker threads under one deadline scheduler (`pread`; the Windows `ReadFile` path has not been compiled).
   - [x] Workers decode straight into Vulkan staging memory.
   - [ ] `io_uring` on Linux and `IoRing` on Windows. Waits for the Linux and Windows test machine.
3. **Hybrid Terrain, Biome PCG & Spline Infrastructure:**
   - [x] Heightfield terrain paired with volumetric overhang and island meshes; biome splatting from a three-level surface cache; smooth per-biome atmosphere and parametric grading.
   - [x] Deterministic seeded generation of rocks, forests, snow lines and city, with non-destructive override layers.
   - [x] Terrain-conforming spline roads and bridges.
   - [x] Data-driven biome graphs, runtime virtual texturing of the ground, colour-grading LUTs, city walls and spline riverbeds; [report](evidence/M8-FOLLOWUPS-2026-12-24.md).
4. **GPU-Instanced Foliage & Impostors:**
   - [x] GPU-culled instanced vegetation with distance impostor cards.
   - [x] Per-biome asset libraries: rock sets named in the biome file, a building kit for the city, plants by biome and growth.
5. **ReShade FX** (added during M8, see [RESHADE_FX.md](RESHADE_FX.md)):
   - [x] ReShade `.fx` effects compiled in the engine and run as render-graph passes, with presets, hot reload and an editor panel.
6. **Open-world look** (added after the exit gate, see [OPEN_WORLD_LOOK.md](OPEN_WORLD_LOOK.md)):
   - [x] Phase 1: low sun and height fog, props and roads that meet the ground, secular road furniture, stone foundations; [report](evidence/OPEN-WORLD-LOOK-2026-12-23.md).
   - [x] Phase 2: erosion maps and four-stratum growth at cook time; [report](evidence/OPEN-WORLD-LOOK-PHASE2-2026-12-24.md).
   - [x] Phase 3: retaining walls, per-biome rock sets and the city rebuild; [report](evidence/M8-FOLLOWUPS-2026-12-24.md). Phase 4 is M9.

**Exit:** Continuous 10 km multi-biome traversal spanning rocky coastline → dense forest → snowy mountain → vertical city → floating island with zero floating-point jitter, streaming main-thread cost ≤ 1 ms, bounded VRAM residency, and verified multi-focus streaming. *(Passed on macOS arm64, 2026-12-23.)*

### M9 — Unified World Field Bus, Reactive Fog, 3-Tier Volumetric Water & XPBD Cloth/Hair

**Goal:** Unify atmosphere, water, cloth, hair, and vegetation into one reactive physical world ([notes/thoughts.md](../notes/thoughts.md) §3, §4, §7).

**Progress:** `████████░░░░░░░░░░░░` **16 of 40** lines below done, 2026-12-28. The lines differ much in size, so this counts steps and not effort.

| Part | | Done |
| --- | --- | --- |
| Field bus | `██░░░░░░░░` | 1 of 4 |
| Fog, mist and clouds | `████████░░` | 4 of 5 |
| Water | `████░░░░░░` | 8 of 19 |
| Cloth, hair and plants | `██░░░░░░░░` | 1 of 5 |
| Surfaces and picture | `███░░░░░░░` | 2 of 6 |
| Showcase | `░░░░░░░░░░` | 0 of 1 |

**In work:** nothing. How rivers and calm water look is done. Next: "Speed: beside the sea, in surf and on rivers", because the heaviest views leave little room below 16.67 ms.

1. **Unified World Field Bus (Cosmetic GPU Clipmaps + Authoritative Weather State):**
   - Shared **3D Wind/Velocity & Impulse Clipmap** (ambient wind + curl turbulence + moving entity/explosion/fire impulses) and **Surface Wetness/Snow/Heat Clipmap** driving PBR porosity/roughness, Jolt friction, and all simulation passes below.
   - [x] Weather state, wind and ground clipmaps, impulses, plants, ground materials and Jolt friction; [report](evidence/M9-FIELD-BUS-2026-12-25.md).
   - [ ] Shelter from rain and snow under roofs.
   - [ ] Motion vectors for swaying plants.
   - [ ] A weather panel in SAGE·Lab, with the wind over the sea.
   - Enforce strict separation between authoritative Jolt gameplay state and client-local cosmetic GPU simulation (ADR 0002 §6).
2. **Reactive Volumetric Atmosphere & Clouds:**
   - Upgrade M4's 32³ Aerial LUT into a **Camera-Frustum Temporal Froxel Volumetric Fog** volume (`160×90×128+`) coupled to VSM/CSM shadows, dynamic fire/local lights, and Hillaire multi-scattering sky gradients.
   - Inject a bounded **Player-Centered GPU 3D Eulerian Velocity/Density Grid** so character movement, weapons, and fire physically swirl and part the fog; add temporal quarter-res volumetric clouds with ground shadows.
   - [x] Fog volume with ground mist, sun shadows, sky and local lights, thinned by blasts and moving bodies; [report](evidence/M9-FOG-VOLUME-2026-12-27.md).
   - [x] Compare empty space, a homogeneous slab and a moving thin fog bank with the [volume fixtures](REFERENCE_PROJECTS_PROPOSAL.md). Check transmission against the analytic result. Interval skipping met its rule (≥25% of samples saved, ≤0.01 absolute error, no missed occupied interval) but is not used, because the world's haze leaves no block empty.
   - [x] Eulerian velocity/density grid around the player with a pressure solve, so that fog swirls and flows around obstacles; [report](evidence/M9-AIR-GRID-2026-12-27.md).
   - [ ] Show in the streamed world: mist that flows around a building, and firelight in moving mist.
   - [x] Quarter-resolution volumetric clouds with ground shadows, tied to the weather; [report](evidence/M9-CLOUDS-2026-12-27.md).
3. **3-Tier Proximity-Activated Volumetric Water:**
   - **Far-field:** GPU Compute **FFT Spectral Ocean Cascades** with shoreline SDF wave refraction/damping and Jolt buoyancy sampling.
   - **Mid-field:** Player-centered GPU Compute **Conservative 2.5D Shallow Water Equations (SWE)** clipmap reacting to terrain bathymetry, shore run-up, rivers, and Jolt bodies.
   - **Near-field:** **Proximity-Activated GPU Narrow-Band FLIP / PBF** volumetric liquid bubble that spawns/activates only around active focus radii via mass-conserving SWE ↔ particle exchange and hibernates cleanly (zero idle GPU cost) when out of range.
   - Volumetric Beer-Lambert depth extinction, subsurface wave scattering, caustics, and RT-OFF/RT-ON reflections.
   - [x] Far field: the sea as three FFT cascades that follow the weather, turned towards the beach and calmed by depth and shelter, with surf, whitecaps, depth colour, light through crests, caustics and a view from below. Bodies float on the same waves without a GPU; [report](evidence/M9-OCEAN-2026-12-27.md).
   - [ ] Far field: digging or building at the shore changes the waves.
   - [ ] Far field: waves cast shadows.
   - [x] Mid field: rivers that carry bodies and are felt without a GPU, and a shallow-water grid of 128 m around the player for surf that runs up the beach, boulders in the current, wakes and water that flows over the ground; [report](evidence/M9-SHALLOW-WATER-2026-12-27.md).
   - [ ] Mid field: a clipmap instead of one grid.
   - [ ] Mid field: rain fills streams.
   - [ ] Mid field: a dam changes the river that bodies feel.
   - [ ] Mid field: an underwater view inside a river.
   - [ ] Speed: beside the sea, in surf and on rivers a frame takes 17 to 22 ms at 1920 × 1017 on the M4 Pro (Debug build, 2026-12-28), and 16.67 ms is the limit. Measure larger sizes offscreen and in small steps: heavy frames slow the whole desktop. [Figures](evidence/M9-SHALLOW-WATER-2026-12-27.md).
   - [x] Near field, first version: water thrown up within 28 m of the player as position-based particles, exchanged with the mid field without loss, and no work when nobody is near; [report](evidence/M9-NEAR-FIELD-2026-12-28.md).
   - [ ] Near field: a FLIP/PBF volume for the body of the water, so that it overturns and fills containers. Today that is a height field.
   - [ ] Near field: spray from surf.
   - [ ] Near field: spray casts shadows and wets what it hits.
   - [ ] Near field: more than one viewer.
   - [x] River beds with something in them: gravel, cobbles and boulders as large as the river's floods could move, bars on alternate sides and on the inside of bends, driftwood on the bars; [report](evidence/M9-RIVER-BEDS-2026-12-28.md).
   - [x] Rivers that vary: they wind, are 0.70 to 1.45 times their mean width, and run through deep pools on the outside of bends and shallow riffles with broken water; [report](evidence/M9-RIVER-SHAPE-2026-12-28.md).
   - [x] Water plants and wet banks: reeds, pondweed that bends with the current, algae on stones, roots at the edge, and dark wet ground beside the water; [report](evidence/M9-WATER-PLANTS-2026-12-28.md).
   - [x] Each water its own look: clear, green or brown by the biome file, browner in a flood, and stirred up where someone wades. The view bends where it enters the water; [report](evidence/M9-WATER-LOOK-2026-12-28.md).
   - [x] Planar reflection for the one calm water level in view, with ray tracing off: the mirrored view is drawn at reduced resolution, clipped at the water and disturbed by its waves. Only runs when such water is visible; elsewhere screen-space reflections stay. 2026-12-28: [report](evidence/M9-PLANAR-REFLECTION-2026-12-28.md). Mirrors in rooms remain [OPT.1](#opt1--portals-mirrors-and-3d-skyboxes-p6).
4. **GPU XPBD Cloth, Strand Hair & Interactive Foliage:**
   - Unified **Vulkan Compute XPBD Solver** for garments, capes, banners, ropes, and hair guide-strands with Jolt capsule collision, aerodynamic wind drag, and automatic distance LOD/sleep.
   - **Marschner/Chiang Dual-Scattering Hair BSDF** (close-range strands → mid/far cards), **Charlie Sheen woven fabric BSDF**, and **Interactive Foliage** (pivot-baked hierarchical wind + player-contact bend-away with damped spring recovery).
   - [x] XPBD solver for banners, capes and ropes: wind drag, bodies and blasts, sleep and distance steps. 2026-12-28: [report](evidence/M9-CLOTH-2026-12-28.md). Banners, curtains and ropes hang in the streamed world. A holder that moves works in the test; a cape on a character waits for characters ([M10](#m10--gameplay-foundation-characters-animation-spatial-audio-gpu-vfx--3d-crowd-ai)), and hosts cannot hang cloth of their own yet.
   - [ ] Woven fabric shading (Charlie sheen, light through thin cloth).
   - [ ] Hair guide strands on the same solver, with cards further away.
   - [ ] Marschner/Chiang dual-scattering hair shading.
   - [ ] Plants bend away on contact and spring back.
5. **Surface and Picture Finish** (checked against the code on 2026-12-27):
   - Already in the streamed world: tiling procedural noise for ground, rock, wood, gusts and mist; GTAO; ACES filmic tone mapping, selectable beside the default AgX.
   - [x] Emissive bloom in the streamed world: multi-level, energy-conserving, before tone mapping, with SAGE·Lab's Bloom Gain and Bloom Knee. Lantern paper now shines by itself; [report](evidence/M9-ROCK-RELIEF-BLOOM-2026-12-27.md).
   - [x] Relief on rocks and cliffs: ledges, beds, joints and grain tilt the normal on all three axes and fade with distance; [report](evidence/M9-ROCK-RELIEF-BLOOM-2026-12-27.md). Outlines stay smooth, and ledges cast no shadows.
   - [ ] Tangent-space normal, occlusion and roughness maps from glTF materials in the visibility-buffer renderer. Today only the path tracer reads normal maps.
   - [ ] Sun shadows whose edges widen with distance from the object that casts them (blocker search in the cascades). Today the edge is soft but about equally wide everywhere.
   - [ ] Subsurface scattering for wax, paper lanterns, jade, snow and skin: wrapped and back light by thickness for all, screen-space diffusion for skin before [M10.3](#gate-m103--animation-motion-matching-and-active-ragdoll). Today only leaves let light through.
   - [ ] Reference stills for each of these with the feature on and off, and its measured GPU cost.

- [ ] The showcase below, within its frame budget.

**Exit:** Single showcase traversing rocky shoreline → misty lantern-lit street → windy tower bridge proving: shoreline waves interact with terrain, near-player volumetric FLIP splashes activate and hibernate cleanly on proximity, fog visibly swirls around movement and firelight, cloth/hair/foliage respond coherently to the same wind and contact impulses, and lanterns bloom, rocks show relief and still water mirrors the scene, within desktop frame budgets.

### M10 — Gameplay Foundation, Characters, Animation, Spatial Audio, GPU VFX & 3D Crowd AI

**Goal:** Populate *Meiro*'s massive cities, forests, and battlefields with responsive characters, acoustics, effects, and scalable AI ([notes/thoughts.md](../notes/thoughts.md) §0).

**Order:** M10.1 and M10.2 come first. M10.3 to M10.6 all need M10.2 and can then run in any order, except that lip-sync joins M10.4 to the face shapes of M10.3.
`P` numbers refer to the [parity proposal](SURREAL_ENGINE_PARITY_PROPOSAL.md); see [adopted proposals](#adopted-proposals).

#### Gate M10.1 — crash reporter, console and input map (P1, P2)

**Entry:** none for the crash reporter, which may start during M9. The console and input map follow the M9 exit gate.

- [ ] Crash handler for macOS (`sigaltstack`), Windows (`MiniDumpWriteDump`) and Linux (`sigaction`), safe to run inside a signal. It records native stacks, recent log lines, `VK_EXT_device_fault` breadcrumbs and build and driver versions.
- [ ] A separate process shows the crash and writes one `.zip` with personal paths removed. Player and SAGE·Lab both use it.
- [ ] Console variables and commands in `engine/src/core/console.*`, exposed through `sage2_console_abi.h`: typed values, flags, completion, commands chained with `|`.
- [ ] `[Sage2Exec("name")]` in `Sage2.SourceGen` registers C# commands without reflection.
- [ ] Input map from keys, gamepad and aliases to `Sage2InputState` command frames. User settings are saved as a difference from the shipped defaults. A project's own actions go into `.sage2/project.meta.json`, which so far lists the engine's three buttons, and from there into `Sage2Inputs`.
- [x] Run fixed ticks from a clock that is independent of rendering, in the player and in SAGE·Lab (`runtime/common/fixed_step.hpp`). A stalled frame catches up by at most 15 ticks. [Report](evidence/M10.1-PLAY-CLOCK-2026-12-27.md).
- [ ] Interpolate poses between ticks, so that motion is also smooth when the display runs faster than 60 Hz. The player still sleeps 16 ms after every frame; remove that from Play at the same time.
- [ ] Record tick-indexed commands independently of render pacing. Replay the same MarbleCourse log at 30, 60 and 144 Hz and compare authoritative checkpoints. Keep substitution of lost commands and peer identity outside the input map.
- [ ] Drop-down console and live statistics in the player through `Sage2OverlayApi`; command entry in SAGE·Lab's existing Console page.

**Exit:** a CTest crashes a child process on purpose and finds a complete, valid bundle without a hang. Variables, chained commands and `[Sage2Exec]` work in CoreCLR, after a hot reload, and in Native AOT. A rebound key survives a restart and leaves the shipped file untouched. At 30, 60 and 144 Hz, MarbleCourse runs at the same speed and reaches the same checkpoints on the same ticks. Crash capture counts only for hosts where it has run.

#### Gate M10.2 — character controller, volumes, spatial queries and script timing (P5, P7)

**Entry:** M10.1; M9 water surface height for swimming.

- [ ] Spatial queries for C# through the C11 ABI: ray, swept sphere/box/capsule, overlap and line of sight. Today only a single ray (`Sage2WorldApi`) is exposed.
- [ ] Character controller on `JPH::CharacterVirtual` with 64-bit positions: grounded (step-up, slope limit, ledge guard, M9 surface friction), airborne, swimming, flying and climbing.
- [ ] Kinematic movers that carry characters, including rotation, and report when they are blocked.
- [ ] Volumes with separate body, foot and head probes and enter/exit events, for gravity, drag, currents, hazards and reverb.
- [ ] Entity timers, automatic expiry and trigger enter/stay/exit events, all counted in fixed ticks.
- [ ] `Sage2.Gameplay`: a typed state machine with waits (`WaitSeconds`, `WaitMoveTo` and others), generated by SourceGen, without reflection and without allocation per tick.
- [ ] An error in one entity's script stops that script only. The game and SAGE·Lab run on, the entity is marked with the full stack trace, and a hot reload starts it again. In development builds a tick that takes too long is reported with the name of the script; it is not cut off, because .NET cannot stop running code safely. Today one game class holds all scripts, so this waits for scripts per entity.

**Exit:** CTests cover stairs, slopes, ledges, a moving and turning lift, a blocked mover, and swimming to shore, with the same results at the origin and 10 km away. Timers, trigger edges and state changes are identical in CoreCLR and Native AOT, and a reload in the middle of a state neither leaks nor calls old code. A player walks the M8 world with this controller.

#### Gate M10.3 — animation, Motion Matching and active ragdoll

**Entry:** M10.2.

- [ ] Validate a [character compatibility fixture](REFERENCE_PROJECTS_PROPOSAL.md) before cooking. Check rest transforms, skeleton, vertex mapping and garment fit across LODs. A mismatched part is named before export. Review seated and bent-elbow poses.
- [ ] GPU skeletal skinning emitting per-vertex skinned motion vectors for M7 TAA/RT.
- [ ] Compressed clips, additive/layered blend spaces, skeletal retargeting and facial morph targets.
- [ ] Uneven-terrain foot/full-body IK and **Motion Matching** locomotion search driven by the M10.2 controller.
- [ ] Jolt PD-motor active ragdolls, with a clean handover from and back to the controller.

**Exit:** a Motion-Matched character crosses stairs, slopes and shoreline, falls into a ragdoll and recovers. No ghosting from missing motion vectors with TAA, RT off and on; skinning and search times are recorded.

#### Gate M10.4 — spatial audio and acoustics (includes P4)

**Entry:** M10.2 (occlusion rays and reverb volumes).

- [ ] `sage2_audio_abi.h` and a silent, clock-driven `NullAudio` device first, so tests and headless hosts need no sound hardware. Tests can read the mixed samples of each step and measure loudness, panning and fall-off with distance.
- [ ] Streaming QOA/Opus/WAV banks with no allocation in the audio callback, voice priorities and loop points.
- [ ] 3D spatialization/Doppler, Jolt raycast occlusion, biome/interior Hadamard FDN reverb zones and authorable DSP buses.
- [ ] Adaptive music stems with crossfades and section changes on the beat.
- [ ] Physical-material footsteps/impacts driven by M9 surface state.
- [ ] Speech analysis that drives the M10.3 face shapes.
- [ ] Decide on tracker music (`libopenmpt`): vendor it as an optional build feature or drop it, and record why.

**Exit:** headless `NullAudio` tests prove voice stealing, loop wrap, crossfade curves and repeatable speech analysis, with a hooked allocator showing no allocation in the callback. A recorded walk from forest to interior shows occlusion and reverb changing.

#### Gate M10.5 — GPU VFX, render-to-texture and HDR output (includes P10, P11)

**Entry:** M9 exit gate and M10.2.

- [ ] Data-driven GPU emitter/ribbon/mesh particle system reading M9's Velocity Field & SWE/Terrain heightfields: fire embers, rain splashes, falling rain and snow, battlefield smoke/sparks, lit by M7 clustered/RT lighting.
- [ ] Camera-facing sprites with flipbooks, and light coronas hidden by depth.
- [ ] Render-to-texture: a second camera or an overlay page drawn onto a material at its own refresh rate.
- [ ] Budgeted compute-generated textures (fire, ripples, noise).
- [ ] HDR10 and linear scRGB output where the display offers it, with paper-white and peak-brightness settings. The swapchain accepts only 8-bit sRGB today.

**Exit:** one live scene shows a camera monitor, a text terminal on a mesh, occluded lantern coronas and weather particles with 0 validation errors. HDR transfer functions match reference values, and a display without HDR falls back to SDR.

#### Gate M10.6 — navigation, perception and tiered crowds (includes P14)

**Entry:** M10.2 and M10.3.

- [ ] Choose the navmesh base: the pinned but unused `vendor/recastnavigation` submodule or our own builder. Record the decision.
- [ ] Tiled dynamic navmesh + **3D volumetric navigation** for vertical cities and floating islands, through `sage2_nav_abi.h`.
- [ ] Typed links for doors, ladders, lifts and jumps, with agent abilities and changing costs.
- [ ] Perception: sight cones with several rays spread over ticks, hearing fed by gameplay noise events, and faction hostility.
- [ ] Utility/behavior trees and **tiered ECS Crowd LOD** (1,000+ background agents promoted seamlessly to full Jolt/skinned/AI characters near focus points).

**Exit:** agents take the cheapest route over links that open, close and change cost. Sight, hearing and faction rules hold with 1,000+ agents within the recorded budget. Hearing works with `NullAudio`.

**M10 exit:** Populated vertical city + battlefield skirmish slice running 1,000+ tiered agents, responsive Motion-Matched player traversal, occluded/reverberant biome audio, and GPU VFX within the 16.67 ms desktop budget, with all six gates passed.

### M11 — Production Authoring Scale, DDC, Prefabs, Saves, In-Game UI, DCC Interchange & Shipping Export

**Goal:** Close the studio-grade authoring, iteration, and shipping loop in SAGE·Lab and the standalone Native AOT player.

**Order:** M11.6 and M11.7 need little of the rest and may start as soon as M11.1 passes, so that small and 2D projects can ship before the *Meiro* release of M11.8.

#### Gate M11.1 — derived data cache and command line (includes P15)

**Entry:** LAB.1, which created `sage2_cli` with `new`, `check` and `build`, and LAB.5, which adds templates.

- [ ] Content-addressed derived data cache keyed by source hash, cooker version, settings, and target profile (local + shared filesystem cache, corruption recovery) feeding M6 Cluster-DAG, virtual texture, and biome cooks.
- [ ] A small text file beside every source asset (`<asset>.meta`) holds its GUID, those of its parts and its import settings, and goes into version control. Today a GUID follows from the folder's place, so renaming a folder or adding a mesh changes it. The SQLite database becomes an index that can be deleted and rebuilt. Projects made before are converted once, with their GUIDs kept.
- [ ] SAGE·Lab and the exported player read the same cooked form of each asset through the same code.
- [ ] Make the [geometry quality report](REFERENCE_PROJECTS_PROPOSAL.md) an opt-in derived artifact, once its [trial](#reference-experiments-with-adoption-criteria) has passed on two asset collections. The trial can run before this gate. If it fails, drop this item and record why.
- [ ] More `sage2_cli` commands: `cook`, `export`, `validate-scene`, `nav-bake` and `collision-probe`: no prompts, fixed exit codes, JSON messages.

**Exit:** a second cook does no work, one changed asset recooks only what depends on it, and a damaged cache entry is rebuilt. Cached and clean cooks are identical to the byte. Moving a model with its `.meta` file, importing it again after adding a mesh, and deleting the database each leave every reference intact.

#### Gate M11.2 — prefabs, one file per actor, saves and travel (includes P9)

**Entry:** M11.1.

- [ ] One table describes every saved engine component: fields, types, ranges, units and defaults, registered explicitly and without RTTI. Scene files, the Inspector, M11.4 and LAB.18 all read it. C# scripts keep their generated metadata from LAB.2.
- [ ] Scene and prefab files (versioned text, `SAGE2SCENE 3` today) are brought up to date one version at a time, with a before and after file in the tests for each step. A file from a newer SAGE2 is refused with a clear message, and unknown entries survive loading and saving.
- [ ] Nested prefabs/variants with stable property overrides over persistent 128-bit GUIDs. An override names its component and field. Changing the prefab keeps overrides; an override can be written back, dropped singly or all at once, and an instance can be detached. Undoing and redoing a creation keeps its GUID.
- [ ] **One-File-Per-Actor** world partitioning in SAGE·Lab for conflict-free editing.
- [ ] Versioned, atomic saves and persistent unloaded-world state through `sage2_persistence_abi.h`: write a temporary file, check it, rename it, keep the previous slot.
- [ ] Travel between worlds by address (`world#spawn?option=value`), carrying entities marked as persistent.
- [ ] Optional C# package `Sage2.Narrative` for story flags and dialogue, stored in the same saves.

**Exit:** a save cut off at any point leaves the previous one readable. Player and inventory survive travel, no process-local handle is ever written, and a save from the previous version still loads. Two authors edit different actors in one area without a merge conflict. Saving, loading and saving a scene that uses every component with values other than the defaults gives identical bytes, and a component missing from that scene fails the test.

#### Gate M11.3 — in-game UI, localization and camera rails (P12, P8)

**Entry:** textured quads and sprite atlases from LAB.6; the input map from M10.1.

- [ ] Overlay additions: nine-slice images, text spans and nested clipping; text input events through the C11 ABI.
- [ ] `Sage2.UI` in C#: layouts, buttons, sliders, lists, text input and dialogs, with keyboard and gamepad focus.
- [ ] UTF-8 text tables with fallback languages and live switching.
- [ ] Camera rails on M4 splines: pose, field of view, time scale, fades and event cues, edited in SAGE·Lab with gizmos and undo.

**Exit:** a settings and pause menu works by mouse, keyboard and gamepad in the Native AOT player, switches language live and allocates nothing per frame once open. A camera rail repeats exactly and resets TAA history on cuts.

#### Gate M11.4 — live inspection and layout views (P3, P15)

**Entry:** M10.1; the orthographic camera from LAB.6.

- [ ] Find entities by pattern, watch and change their properties, and trace events, in CoreCLR and Native AOT, from generated metadata.
- [ ] Development builds pause on a script error, select the entity in SAGE·Lab and show its recent events.
- [ ] One view or four (top, front, side, perspective) with wireframe in SAGE·Lab.

**Exit:** CTests cover search, watch and edit over the C11 ABI, and show that tracing allocates nothing when off. A capture shows four live views with 0 validation errors.

#### Gate M11.5 — host-only DCC interchange

**Entry:** M11.2. The [Blender asset bridge](DCC_IMPORT.md) already exists.

- [ ] Separate host tools/bridges (keeping heavy/GPL/proprietary SDKs out of core runtime) for **OpenUSD** scene layout import and **Alembic** baked caches.
- [ ] A local-socket **Blender Live-Link** bridge into SAGE·Lab.

**Exit:** a USD layout and an Alembic cache import with GUIDs that survive re-import. A move in Blender appears in SAGE·Lab, and losing the connection loses no work.

#### Gate M11.6 — project export (includes P15)

**Entry:** M11.1 (and through it LAB.5). For macOS also [MAC.3](#gate-mac3--the-switch); for Windows and Linux also [QA.3](#gate-qa3--explicit-vulkan-on-discrete-cards).

**Today:** the player only runs built-in modes and MarbleCourse, takes its game library and manifest as arguments, and looks for effects and the Vulkan library at paths fixed when it was built. It cannot be copied to another computer.

- [ ] A general player that starts any project from a small settings file beside its files. No path from the build machine remains in any shipped file.
- [ ] `.sage2pak`: one read-only file of aligned, hashed blocks holding the manifests and 64 KiB pages, with overlays for add-ons, and `sage2_cli pack`.
- [ ] **Export** in SAGE·Lab and `sage2_cli export`, with the same result. Profiles in `sage2.project.json` hold name, version, icon, identifier, publisher, platforms, content to include, and development or release build.
- [ ] Use a staged artifact manifest compatible with LAB.12 and LAB.13. Include declared game providers, versions, runtime dependencies and notices only for enabled profiles. Test an offline export with neither Tubular nor virtual device tooling installed. M11.6 must work with the default .NET producer alone.
- [ ] A complete application folder for each platform, holding only what the project uses:

| Platform | Result | Files beside the executable |
| --- | --- | --- |
| macOS 26 or later, Apple silicon | `<Name>.app` | Engine and game libraries, KosmicKrisp and the Vulkan loader, packs, icon, notices |
| Windows | `<Name>.exe` with icon and version details | Engine and game libraries, Microsoft C++ runtime if needed, packs, notices |
| Linux | `<name>` with desktop entry and icon | Engine and game libraries, packs, notices |

MoltenVK is not shipped. An application for older macOS or Intel Macs would need it, and that is only built if the project decides to support them. Windows and Linux use the driver of the graphics card, which is never bundled; the application checks its version and features at start.

- [ ] Check before building: missing start scene, broken references, scripts that do not build, missing platform files. Every scene to be shipped is loaded once without a window. Each finding has a fixed code, the same in SAGE·Lab, in `sage2_cli export --validate` and in its JSON output.
- [ ] Build in a temporary folder and start the finished application there for 300 frames without a window, before signing and again after it. Only if it runs without an error does it replace the previous export.
- [ ] Packing the same content in any order gives the same bytes.
- [ ] Settings, saves and logs go to the user's own folders, never into the application folder.
- [ ] At start, check for Vulkan 1.3 and the required features and explain in plain words what is missing.
- [ ] Generate the license notices and SBOM from what was really included. Debug symbols go to a separate archive.
- [ ] Optional signing, by a command the author sets, with certificates kept in the system's own store and never in the project. Unsigned exports are labelled as such.

Native AOT cannot build for another operating system, so each platform is exported on its own host. Exporting for a platform the host cannot build says so instead of producing something incomplete.

**Exit:** a 3D and a 2D project are exported, moved to a folder with spaces and non-English letters in its path, and run on an account or machine without the SDK, .NET, Qt or this repository. A scan finds no build path, SQLite, Qt or CoreCLR. Editor and command line exports hold the same files. A damaged pack is refused. A project with six planted faults reports exactly those six in SAGE·Lab and on the command line, and an export that fails its start leaves the previous one untouched. Each platform counts only once this has run on it.

#### Gate M11.7 — installers

**Entry:** M11.6.

One description of the installation in `sage2.project.json`, turned into the package each platform expects. The packages are built by existing tools, not by an installer of our own.

- [ ] Start from CPack, which comes with CMake and is BSD-licensed. SAGE·Lab and `sage2_cli package` write its settings, so authors never edit CMake.

| Platform | Default | Also offered |
| --- | --- | --- |
| macOS | Disk image (`.dmg`) | `.pkg`, when something must be installed outside the application |
| Windows | Setup program through NSIS | `.zip`; MSI through WiX |
| Linux | AppImage | `.deb`, `.rpm`, `.tar.gz` |

- [ ] The author chooses what the project needs; anything not chosen is left out of the installer:
  - for this user or for the whole computer, start menu and desktop entries, file types and link addresses;
  - optional parts such as extra languages, high-resolution textures or add-ons;
  - required components, minimum system version, graphics support and free space, checked before anything is copied;
  - license page, languages, images, and installation without questions for managed computers.
- [ ] Updating replaces the older version in place. Removing it deletes only what was installed and asks before touching saves.
- [ ] A cancelled or failed installation leaves the computer, or the previous version, as it was.
- [ ] Signing and, on macOS, notarization. Both need the project owner's own certificates and accounts, which SAGE2 cannot supply.
- [ ] Check the license of every installer tool before it becomes a default, because part of it ships with each game. Already known: Qt Installer Framework is GPLv3 and is not used; [WiX 6 and later](https://docs.firegiant.com/wix/osmf/) charge a maintenance fee for revenue-making use; [Inno Setup](https://jrsoftware.org/isorder.php) asks commercial users to buy a license.

Delta patches, automatic updates and store uploads are not part of this gate.

**Exit:** for each platform, on a clean system: install, play, update from an older version, and remove. Saves survive the update and the removal, nothing else is left behind, and a cancelled installation and a full disk are both undone. A small 2D project and a project with optional parts and file types are built from the same framework. Signed and unsigned results are reported separately, and a platform that has not been run is recorded as not verified.

#### Gate M11.8 — zero-stutter release

**Entry:** M11.1 to M11.3 and M11.7.

- [ ] Offline **PSO Precompilation Manifests** covering cooked material × pass permutations.
- [ ] Signed release manifests that cover every shipped file.
- [ ] A **Native AOT** release of a vertical-slice *Meiro* region, exported and installed through M11.6 and M11.7.

**Exit:** the installed region boots cold with zero frame-thread shader compilation hitches, and an altered file is refused.

**M11 exit:** An author edits a multi-biome *Meiro* slice in SAGE·Lab (prefabs, biome PCG overrides, materials, scripts), cooks incrementally via DDC, exports a standalone Native AOT player with zero SQLite/Qt/CoreCLR linkage and zero cold-traversal shader stutter, and installs it from its own installer, with all eight gates passed.

### M12 — Living World: Growth, Farming, Wildlife and Disasters

**Goal:** the world changes by itself over days and seasons, and what lives in it answers to weather, water, ground and people. Added 2026-12-28.

**Rules for every M12 gate:** whatever changes play (a crop's age, a herd's place, a flood's level) is authoritative: it advances on fixed ticks, is saved, and gives the same result on every machine. Leaves, single fish and insects are cosmetic. Nothing is simulated for places that nobody is near: they catch up in one step when somebody comes back.

| Gate | Result | Needs |
| --- | --- | --- |
| M12.1 | Seasons, plant lifecycles and farming | M10.2, M11.2 (saves) |
| M12.2 | Fish, insects, birds and land animals | M10.3, M10.6; M9 water plants for the fish |
| M12.3 | Floods, storms, landslides, fire and earthquakes | M9 exit, M10.5, M12.1 |

#### Gate M12.1 — seasons, plant lifecycles and farming

- [ ] Calendar and seasons that drive the M9 weather: temperature, rain, snow, length of day.
- [ ] Plants with an age: seed, seedling, grown, flowering, fruit, dying, dead wood. The cook already grows forests over 40 years with light, soil, water and wind (`growth.cpp`); the same rules go on from there during play, in coarse steps.
- [ ] Soil that remembers: moisture from rain, rivers and watering, and nutrients that crops use up and rest, compost and floods give back.
- [ ] Farming on top of it: till, sow, water, weed, harvest, orchards and fallow. Crops are data files; rules are C#.
- [ ] Plants replaced or resized in a running world without a hitch.

**Exit:** a field and the forest edge beside it run through one year in minutes. Two machines and a saved and reloaded game reach the same state, a field left alone for a season catches up to the same result as one that was watched, and the frame time stays within budget.

#### Gate M12.2 — wildlife

- [ ] Fish: shoals that keep to the depth and current they like, hide behind boulders and scatter from splashes. Far away they are only shadows and rings on the water.
- [ ] Insects and other small life as cosmetic swarms: fireflies, dragonflies over water, butterflies on flowers, bees. They follow season, time of day, wind and rain.
- [ ] Birds in flocks that perch, feed and take off from noise.
- [ ] Land animals on M10.6 navigation and perception, with needs (food, water, rest, fear), ranges and herds.
- [ ] Populations as numbers per region that rise and fall with food, season and hunting. Animals appear out of sight and their number is the region's own.

**Exit:** a river valley from dawn to night with fish, insects, birds and deer that react to the player and the weather. Populations stay bounded over ten simulated years and survive a save.

#### Gate M12.3 — natural disasters

- [ ] One event system: warning signs, start, strength over time, area, aftermath. Games start events or let the weather do it; the same seed gives the same event.
- [ ] Flood and storm surge from rain and M9 water: the authoritative level rises, bodies float, low ground goes under and mud stays behind.
- [ ] Windstorm: trees bend, break and fall as bodies, and cloth tears loose.
- [ ] Wildfire that spreads by fuel, dryness, slope and wind, with smoke through the M9 fog, and burnt ground that M12.1 grows over again.
- [ ] Landslide and avalanche on steep wet or snowy slopes, from the soil depth that the terrain maps already hold. The changed ground is stored as an edit of the world.
- [ ] Earthquake: ground motion for bodies and camera, falling props, triggered landslides.

**Exit:** a storm floods a valley, brings down trees and one slope, and burns a hillside the next dry season. The place shows it afterwards, also after a save, and recovers over the following years. No event stalls a frame by more than the recorded budget.

## LAB — SAGE·Lab workbench track

**Goal:** an author creates a project outside this repository, writes and debugs C# in SAGE·Lab or in an editor of their choice, keeps it under version control, and can build and launch it on a selected native or virtual device.

This track merges the [C# language server and templates proposal](CSHARP_LSP_AND_TEMPLATES_ROADMAP.md) (gates L0–L5) and the [project and IDE proposal](SAGELAB_PROJECT_IDE_PROPOSAL.md) (gates W0–W6), which overlap. It runs beside M9–M11. Only three engine gates wait directly for it: M11.1 (LAB.5), M11.3 and M11.4 (LAB.6). LAB.14 to LAB.18 wait for engine gates instead: M10.1 to M10.3 and M11.4. If time is short, M9–M11 go first.

**Rules for every LAB gate:** the evidence rules above apply. Nothing from this track enters `engine/` or the shipped player, except the small engine additions named in LAB.6. External tools run as separate processes, are pinned by hash when we supply them, and may crash without losing editor work. Git is never bundled. No secret is written to disk. External editors keep working on the same project files.

| Gate | Result | Needs | From |
| --- | --- | --- | --- |
| LAB.1 | Standalone project format | — | L0 |
| LAB.2 | Metadata bridge, analyzers, quick fixes | LAB.1 | L1 |
| LAB.3 | Shared JSON-RPC transport and language server client | LAB.2 | W0, L2 |
| LAB.4 | Code editor and save–build–reload | LAB.3 | W1, L3 |
| LAB.5 | Project wizard and first templates | LAB.3 | L4, W2 |
| LAB.6 | 2D support and remaining templates | LAB.5, M10.2 | L5 |
| LAB.7 | Git and Jujutsu | LAB.4 | W3 |
| LAB.8 | Radicle | LAB.7 | W3 |
| LAB.9 | C# debugging | LAB.4 | W4 |
| LAB.10 | C++ and mixed debugging | LAB.9 | W5 |
| LAB.11 | Tubular and Oski media tools | A released Oski tool | W6 |
| LAB.12 | User-project .NET, CMake and Bazel providers | LAB.1, LAB.2 | Build B0–B1 |
| LAB.13 | Device profiles, guest deployment and execution | LAB.1, compatible bundle for D1 | Devices D0–D2 |
| LAB.14 | Play while editing: tick stepping, autosave, project check | LAB.4, M10.1 | Action editor |
| LAB.15 | Move timeline, body boxes and follow-ups | LAB.14, M10.2, M10.3 | Action editor |
| LAB.16 | Practice mode and frame data | LAB.15 | Action editor |
| LAB.17 | Stage editor: zones, walls, start points | LAB.14, M10.2, M11.4 | Action editor |
| LAB.18 | Control of a running SAGE·Lab by scripts and AI agents | LAB.14, the read-only trial | Basalt BG1, BG4 |

"Action editor" means the features seen on 2026-12-27 in four screenshots of an editor for 3D fighting games. They were taken over as ideas: no code, file format, icon or character comes from it.

### Gate LAB.1 — standalone project format

**Passed on macOS arm64, 2026-12-25:** [report](evidence/LAB.1-2026-12-25.md), [guide](PROJECTS.md). Linux and Windows have not run.

- [x] `sage2.project.json` with a versioned schema, including room for the export and installer settings of M11.6 and M11.7, and a parser and validator shared by SAGE·Lab and command-line tools.
- [x] Package `Sage2.Bindings` and `Sage2.SourceGen` into a local, repeatable package feed, so projects need no path into this repository.
- [x] **Open Project** and **Recent Projects** in SAGE·Lab load the start scene and the project's own scripts.
- [x] Generated projects keep the AOT and trim analyzers, warnings as errors and locked restores.

**Exit:** a CTest creates a project outside the source tree, builds it offline for CoreCLR and Native AOT, and runs 60 ticks in each. The AOT output links neither SQLite nor CoreCLR.

### Gate LAB.2 — metadata bridge, analyzers and quick fixes

**Passed on macOS arm64, 2026-12-25:** [report](evidence/LAB.2-2026-12-25.md), [guide](PROJECTS.md#assets-and-scenes-in-scripts). Linux and Windows have not run.

- [x] SAGE·Lab writes `.sage2/project.meta.json` atomically whenever assets or scenes change. Input actions and biomes are the engine's fixed lists; M10.1 adds a project's own actions.
- [x] `Sage2.SourceGen` turns it into constants (`Sage2Assets`, `Sage2Scenes`, `Sage2Inputs`, `Sage2Biomes`).
- [x] New diagnostics: `SAGE2004` unknown asset or scene, `SAGE2005` reflection or code unfit for AOT, `SAGE2006` direct input polling in `fixed_update`.
- [x] Quick fixes in a **separate assembly**, `Sage2.CodeFixes`. They need Roslyn's Workspaces library, which the generator must not reference. No extra package is pinned: the .NET SDK, itself pinned by SHA-512, holds the library in the compiler's own version.

**Exit:** tests cover every diagnostic and fix, identical output from identical input, and no regeneration after an unrelated edit. A renamed asset becomes a compile error at each use.

### Gate LAB.3 — JSON-RPC transport and language server client

**Passed on macOS arm64, 2026-12-27:** [report](evidence/LAB.3-2026-12-27.md), [guide](LANGUAGE_SERVER.md). Linux and Windows have not run.

- [x] One `JsonRpcStdioTransport` over `QProcess`, used by the language server here and the debuggers in LAB.9: framing, partial reads, timeouts, cancellation and restart after a crash.
- [x] Choose the server by test: run `csharp-ls` and `Microsoft.CodeAnalysis.LanguageServer` through the exit checks below. Pin the winner by SHA-512 in `sdk/lsp-tool.json` and keep the command configurable. `Microsoft.CodeAnalysis.LanguageServer` won; it is published as `roslyn-language-server`.
- [x] `LspClient`: document sync, diagnostics, completion, hover, signature help, definition, references, rename and code actions.

**Exit:** a headless CTest opens a LAB.1 project; sees `SAGE2001` appear and clear; completes both SDK and generated `Sage2Assets` names; jumps into generated code; and shuts down leaving no process behind. Killing the server restarts it.

### Gate LAB.4 — code editor and save–build–reload

This gate goes straight to Scintilla. The simpler `QPlainTextEdit` editor of proposal gate L3 is not built.

- [ ] Vendor Scintilla and Lexilla (HPND license) as pinned snapshots. **QScintilla is GPLv3 and must never be used:** configuration fails if its headers or library are found in the build, and the dependency audit checks the linked result.
- [ ] Qt widget: first check the one in Scintilla's own source tree (`qt/ScintillaEditBase`, unrelated to QScintilla). Use it only if every file carries Scintilla's permissive license and it builds with shared Qt6 Core/Gui/Widgets alone. Otherwise write our own adapter (the proposal estimates 1,500–2,000 lines).
- [ ] Start the language server for trusted projects only, with its state, log and a restart command visible. Put it in a Windows job object, so that a crash of SAGE·Lab leaves no process there either.
- [ ] C#, C++, Slang, JSON and diff highlighting; folding, error underlines, completion, hover, go to definition, rename and quick fixes.
- [ ] A Problems page that merges language server and build messages.
- [ ] Save builds in the background and hot-reloads. A failed build keeps the last good scripts running.
- [ ] **Open in external editor**, with reload when files change on disk.
- [ ] A project opens in one SAGE·Lab at a time (`QLockFile`, which is part of Qt Core). A second one says who holds it; a lock left by a crash is noticed and removed. Today two can write the same database and scene.
- [ ] Sizes, spacing and text styles join the colours in `theme.hpp`, with interface scaling from 75 to 200 %. A test checks that text stands out from its background (4.5:1; 3:1 for disabled text and signs) and that every icon really comes from the icon font.
- [ ] Fonts and icons, chosen 2026-12-27. Each is a pinned snapshot with its license, and the about box names them all:

  | Where | Font | To settle |
  | --- | --- | --- |
  | Menus and panels | Inter (in `vendor/Inter`, already used for on-screen text), with Noto Sans CJK behind it | One Noto file with all glyphs is about 36 MB; the Japanese subset is 10 MB. Decide which languages ship and which are an optional download |
  | Code | Maple Mono, with ligatures and distinct look-alikes | Check that the editor widget draws ligatures. M PLUS Rounded 1c is not monospaced; its relative M PLUS 1 Code is, and covers Japanese |
  | Markdown and documentation | Newsreader or IBM Plex Serif | Pick one by looking at both |
  | Splash screen | Gruppo | |
  | Icons | Lucide, Codicons or Material Symbols | Pick one, as an icon font: SVG files need the Qt SVG module, and SAGE·Lab links only Core, Gui and Widgets. Codicons (CC BY 4.0) requires credit |

  HarmonyOS Sans is possible after all. Its [license](https://github.com/openharmony/resources/blob/master/LICENSE_Fonts) is Huawei's own, not the GPL: it allows bundling unmodified copies with software if a prominent notice says so. It is also revocable, which the Open Font License is not, so it should not be the only interface font.

**Exit:** a live capture shows an inspector range broken, underlined, fixed by quick fix, saved and reloaded, with the inspector updated and no surviving old assembly. The license and Qt linkage audits pass, including a test that a planted QScintilla header is refused.

### Gate LAB.5 — project wizard and first templates

- [ ] Extend the template format that LAB.1 started with `templates/core-blank`, so that the wizard, `sage2_cli new` and `dotnet new` can all use it.
- [ ] Wizard steps: template, name and folder, technical choices, optional version control (`git init` or `jj git init` only; remotes come with LAB.7), and a review of the files to be written. Cancelling or failing leaves nothing behind.
- [ ] `sage2_cli new` chooses among the templates and gives the same result as the wizard.
- [ ] Four more templates that use only what the engine already has: `3d-third-person`, `3d-open-world`, `3d-vehicle-spline` and `2d-vector-arcade`. The proposal's sixth, `25d-side-scroller`, needs the plane constraint and moves to LAB.6.

The vehicle spline template stays offline and reusable. [NOISE COMPLAINT](../projects/NoiseComplaint/ROADMAP.md) has separate game content and tests. When NET providers qualify, expose opt-in profile examples separately so the template still builds without a network package.

**Exit:** every template is created in a temporary folder, builds for CoreCLR and Native AOT without warnings, runs 60 ticks, survives a reload and opens with no diagnostics. Wizard and command line write identical files.

### Gate LAB.6 — 2D support and the remaining templates

[SAGE v1 is upstream for 2D](#2d-development-sage-v1-is-upstream).

- [ ] Review the v1 sources listed there and record what is ported. New general 2D features found missing go to v1 first.

Engine additions, each through the C11 ABI with C# layout checks:

- [ ] Orthographic camera with Reverse-Z depth, including picking, gizmos and culling.
- [ ] Plane constraint on `Sage2PhysicsBodyDesc`, using Jolt's `EAllowedDOFs::Plane2D`.
- [ ] Textured quads and sprite atlases in `Sage2OverlayApi`, with v1's pixel-exact sampling, frames and flipping.
- [ ] Tile maps with layers, and v1's tile collision with sliding. Jolt handles free-moving bodies.
- [ ] Import of Aseprite sheets with their JSON, the format v1's sprites already use.

Templates:

- [ ] `25d-side-scroller`, `25d-topdown-tactics`, `2d-sprite-platformer` and `3d-first-person` (on the M10.2 controller).

**Exit:** all nine templates pass the LAB.5 checks. Captures show correct orthographic depth order, and a test shows that constrained bodies never leave their plane. Tile collision and sprite frames match results recorded from v1.

### Gate LAB.7 — Git and Jujutsu

- [ ] One interface over the `git` and `jj` command-line tools: status, diff, commit, branches or bookmarks, fetch, pull and push.
- [ ] History as a searchable graph loaded in the background, with changed files and diffs in the LAB.4 editor, and change marks in its margin.
- [ ] Credentials stay with Git's helpers and the SSH agent. Host key checks are never turned off.
- [ ] Push only on an explicit action that shows remote, branch and commits. Forced pushes need a second confirmation and use `--force-with-lease`.

**Exit:** CTests on temporary repositories cover commit, search, diff and push to a local remote with Git and with `jj` beside Git. A scan finds no secret in project files or settings. A 100,000-commit history shows its first page in under 100 ms.

### Gate LAB.8 — Radicle

- [ ] Detect `rad` and `radicle-node`; show identity, node state and peers; start and stop the node on request.
- [ ] Create, sync and seed a repository. Publishing publicly needs explicit confirmation, because peers keep copies.
- [ ] List, read, comment on and check out patches; list and edit issues, including offline.

**Exit:** a CTest with two local nodes and no public network creates a private repository, syncs it, and opens and merges a patch.

### Gate LAB.9 — C# debugging

- [ ] **First, a trial of `netcoredbg` with our reload.** Its [issue 141](https://github.com/Samsung/netcoredbg/issues/141) (open when checked on 2026-12-25) reports breakpoints lost after an assembly is unloaded and loaded again, which is how SAGE2 reloads scripts. Its README also calls the macOS arm64 build community supported. If the trial fails, a reload during debugging restarts the game process instead. Record the result before building the views.
- [ ] Run the game in its own process for debugging. Play mode runs inside SAGE·Lab today, and a debugger attached to the editor would freeze it, so attaching to the editor's own process is refused.
- [ ] `DapClient` on the LAB.3 transport, with breakpoints, call stack, variables, watches, console and module views.
- [ ] Step into generated code.

**Exit:** a headless CTest stops at a breakpoint in `MarbleController.cs`, reads variables, steps, and stops there again after a script reload or the chosen restart. Killing the debugger leaves SAGE·Lab and unsaved text intact.

### Gate LAB.10 — C++ and mixed debugging

- [ ] `lldb-dap` for the player, tests and the separate game process, with symbol and source path mapping.
- [ ] Readable display of handles, entities, asset pools and `std::expected`.
- [ ] C# and C++ sessions side by side on one process. Two debuggers on one process may conflict, so test this first; if it fails, ship them as separate modes and say so.

**Exit:** a headless CTest refuses the editor's own process, stops in engine code, shows a decoded `Sage2AssetHandle` and survives a debugger crash. The mixed mode result is recorded either way.

### Gate LAB.11 — Tubular suite and Oski media

**Blocked** until there is an Oski tool to run. A stand-in worker can test the protocol but cannot pass this gate.

- [ ] Generalize `ProcessPlugin`, now specific to Blender, into a manifest-driven runner with a job queue, progress, cancel and atomic results.
- [ ] Media inspection and import that keeps GUIDs and colour information.
- [ ] Export of captures and image sequences to H.264, H.265, AV1, VP9 and lossless formats, all encoded by Oski.

**Exit:** a real capture goes through Oski to each supported format with correct colour tags, cancelling leaves no partial files, and neither engine nor editor links a codec.

### Gate LAB.12 — user-project build providers

**Entry:** LAB.1 and LAB.2. Independent of LAB.11. See [build and device contracts](LAB_BUILD_AND_DEVICE_PROPOSAL.md).

- [ ] **B0.** Extract the common build plan, diagnostics, cancellation and artifact manifest from Lab and `sage2_cli`. Preserve schema v1, locked .NET packages, metadata generation, CoreCLR reload, Native AOT and the last successful build. An untrusted project starts no process, and a changed provider or executable asks for trust again.
- [ ] **B1.** Allow each user project to opt into a CMake preset/target or a Bazel label/profile. Collect declared outputs through the CMake File API or Bazel Build Event Protocol. Validate product kind, OS/ISA, RID, ABI, files, runfiles and digests before atomic staging. Keep provider choice separate from execution target. SAGE2 itself continues to use CMake.
- [ ] Declare these targets in an optional, versioned `Build/targets.json`. Without that file, projects behave exactly as today. Tool paths, images and credentials stay in the user's local settings. Until M11.6 exists, the project supplies its own bundle recipe.
- [ ] Add no further provider until a real project supplies a fixture for it. The wizard keeps .NET as the default and does not suggest Bazel for a small C# game.

**Exit:** Lab and CLI agree on the existing blank project. Both native providers build equivalent fixtures that run from clean staging directories without source access. Test cancellation, spaces in paths, a stale build and a missing runfile. A .NET-only project still works without Bazel or CMake installed. Feed validated bundles into M11.6 when available.

### Gate LAB.13 — virtual device manager

**Entry:** D0 can use a prepared image and test bundle after LAB.1. D1 needs one working application bundle producer. Neither Oski nor Bazel is required.

- [ ] **Native runner first.** Run a staged bundle as a process on the developer's own machine through the same checks and result reporting that guests will use. This settles the contract without a virtual machine.
- [ ] **D0.** Create a disposable ARM64 Linux device with direct QEMU, a read-only base, per-run overlay, serial diagnostics and QMP lifecycle control. Probe HVF or TCG on macOS. Exercise ten boots, cancellation, timeout and host restart with no leaked instances or overlays. The [local paused-machine probe](LAB_BUILD_AND_DEVICE_PROPOSAL.md#local-feasibility-check) verified QMP only; no guest has booted yet.
- [ ] **Isolation, from D0 on.** No guest network by default, no project folder or host credentials mounted, and the application runs under an unprivileged guest account. Use an image that may be redistributed or that the developer supplies, and record its digest, firmware and accelerator with every result.
- [ ] **D1.** Separate guest readiness from VM state. A versioned guest runner validates the staged bundle, starts the target and reports stdout, stderr, exit reason and output files. Run a headless target twice from clean state. Reject wrong architecture and preserve application failure status. Report a game crash, a lost guest agent, a cancelled run and a hypervisor failure as different results.
- [ ] **D2.** On Linux compare libvirt-managed QEMU/KVM against a crosvm profile using the same guest protocol. Qualify a second provider and report cold boot, ready time, memory and transfer latency. Adopt crosvm for a profile only if it measurably improves start-up or resource use. Reserve Icicle for a future board-specific workload.

**Exit:** select, launch, inspect and reset a device from Lab and the CLI. Report headless and graphical capabilities independently. Graphical qualification requires an actual SAGE2 window, guest Vulkan feature checks, input and captured output. A host-side render worker cannot supply that evidence.

### Gate LAB.14 — play while editing

**Entry:** LAB.4 (save–build–reload) and M10.1 (input map and recorded commands). Today SAGE·Lab can only start and stop Play, and the gizmos are off while it runs.

- [ ] The running game and the open files sit side by side as tabs. Play, pause, one tick, slow motion and "run to tick" are in one bar.
- [ ] Changes reach the running game. Values and assets apply on the next tick; a script change goes through hot reload; a change that needs a fresh start replays the recorded commands up to the same tick. The bar always says which of the three happened.
- [ ] Edits to files are kept after Play. What the game itself moved is put back, and one command keeps a selected object where it is.
- [ ] Autosave to a recovery copy, never over the author's file, with the time in the status bar and an offer to restore after a crash.
- [ ] **Check Project:** missing files, broken links between assets, scenes and states, values out of range. A click opens the place. `sage2_cli check` reports the same list.
- [ ] One search box for commands, assets, entities and, from LAB.15, moves: grouped, filtered while typing, usable without the mouse.
- [ ] Viewport overlays for colliders, triggers, facing and start points, each switchable, in edit and in Play.
- [ ] Hold the exposure of the edit view, with one key to measure again. It changes neither the scene nor Play; today the only switch is the scene's own setting. Whenever the view differs from the game's camera (held exposure, wireframe, debug picture), a label says so and a click puts it back.
- [ ] Play waits for imports that are still running, and says so.
- [ ] Input history: device input, the resulting command and its tick.
- [ ] A template chooses which large tool buttons and panels are shown first; the author can change and reset that.

**Exit:** a CTest plays the marble course, pauses, steps ten ticks, changes a value and a script, and arrives at the same checkpoint as an uninterrupted run with those values from the start. After Play, a scene without kept changes saves to the same bytes as before. A killed editor restores the last autosave. A project with six planted errors reports exactly those six in SAGE·Lab and on the command line.

### Gate LAB.15 — move timeline, body boxes and follow-ups

**Entry:** LAB.14; spatial queries and typed states from M10.2; skinned clips from M10.3. Sound and effect tracks join when M10.4 and M10.5 exist.

Useful for any game with melee, dodges or tools, not only for fighting games.

- [ ] A move is a readable text file in the project: clip, length in ticks, command, boxes, events and follow-ups. States and commands have their own files. The schema is versioned and documented.
- [ ] `Sage2.Actions`, an optional C# package, runs moves on fixed ticks. It uses the public engine interface only, allocates nothing per tick, and behaves the same in CoreCLR and Native AOT.
- [ ] Timeline in ticks with tracks for animation, boxes, movement, effects, sound and camera: scrub, zoom, trim, snap, copy and undo. The viewport shows the pose at the cursor.
- [ ] Attack, body, push and guard boxes (box, sphere, capsule) attached to bones, active over ranges of ticks, edited with the gizmos and coloured by kind.
- [ ] Commands as directions and buttons with hold, charge and input buffer, shown as symbols that follow the connected controller and taken from the M10.1 input map.
- [ ] Follow-ups: from which tick, on hit, on guard or on miss, into which move. A Branches page draws them as a graph and marks moves that cannot be reached or left.
- [ ] Ready-made movement, guard, hit, down and get-up states that a new character starts with, kept apart from the author's own.
- [ ] Template `3d-arena-duel` with two characters whose models and clips may be redistributed.

**Exit:** a three-move combo is built in SAGE·Lab without writing code. Its replay hits on the same ticks in SAGE·Lab, in the CoreCLR player and in the Native AOT player at 30, 60 and 144 Hz. Moving a box by one tick changes the result as the timeline predicts. Undo returns byte-identical files.

### Gate LAB.16 — practice mode and frame data

**Entry:** LAB.15.

- [ ] Live table for both characters: current move and tick, start-up / active / total, advantage, contact, hit stop, combo count and recovery. It is measured from the running game, and compared with what the files promise.
- [ ] The partner can stand, crouch, jump, guard, copy the player or be played by a second controller.
- [ ] Record inputs into numbered slots and play them back. Let the partner answer with a slot after a hit, after guarding or after getting up, with a delay in ticks.
- [ ] Notes on what went wrong: input too early by so many ticks, follow-up window missed, out of reach.
- [ ] Start from the move being edited, reset to a chosen distance with one key, and export the table as CSV.
- [ ] Recordings are project files, so that a combo can run as a CTest.

**Exit:** for ten moves the measured numbers equal those worked out by hand. A recorded combo passes as a CTest, and fails with a message naming the move and tick after that move is made two ticks slower.

### Gate LAB.17 — stage editor

**Entry:** LAB.14; volumes from M10.2; the four views of M11.4. Zones and stages are ordinary entities of the M8 world, not a second scene format.

- [ ] Draw zones and walls in the 3D or the top view; drag corners and edges, or type sizes in metres. Snap to a chosen grid, 0.25 m by default.
- [ ] A zone carries any number of effects that are added and removed separately: damage at an interval, push, slow, light, fog (through the M9 field bus), sound, out of bounds, or a C# handler. Each says when it acts: always, while someone is inside, on entering or on leaving.
- [ ] Walls with reactions, bounds of the playing area, and start points for each player.
- [ ] Hide everything above a chosen height, show the floor plane and the model's edges, frame the start points.
- [ ] Moving parts of a stage on the LAB.15 timeline, scrubbed in the viewport.
- [ ] **Test Here:** play from the start points or from the camera, and return to the same view.

**Exit:** a walled stage with a damaging floor, a fog zone and a moving part is drawn from an empty scene without code. The damage ticks as set, the 3D and top views agree to a millimetre, everything can be undone, and the exported player shows the same stage. Names in Korean, Japanese and Chinese are displayed and saved correctly.

### Gate LAB.18 — control by scripts and AI agents

**Entry:** LAB.14, and the read-only trial under [reference experiments](#reference-experiments-with-adoption-criteria) has shown a use beyond the JSON output of the command line. If it has not, this gate is dropped.

A program can work in an open SAGE·Lab as a person does: read and change the scene, build scripts, play for a set number of ticks, take pictures, run tests and export.

- [ ] Off until the author switches it on for a project, and visible while it is on: what was asked, what changed, and a Pause button.
- [ ] A local socket that only the same user can open (a named pipe on Windows), not a web server. No port, no key in a file and no Qt Network are needed, and no web page can reach it. M11.5 uses the same socket for Blender.
- [ ] One list of commands with described, checked parameters. Every change goes through the same undo list as the author's own, marked with where it came from. A group of commands is applied completely or not at all.
- [ ] Long commands (play for 300 ticks, export) report back when done and never block the window. Files are written inside the project only, except to a place named by the author.
- [ ] `sage2_cli` sends these commands, and `sage2_cli mcp` offers them to AI agents over stdio. It links neither the engine nor Qt. The command reference is generated from the list, and a test compares it with the committed file.
- [ ] Nothing of this is in `engine/` or in an exported game.

**Exit:** a script without a window creates a scene, builds a C# script, plays 120 ticks, compares a picture and stops, with the same checkpoint twice. Every command has a test that succeeds and one that is refused. Another user's process cannot connect, a group with a failing step changes nothing, undo returns byte-identical files, and the symbol check of QA.1 finds none of it in the player.

## TER — landforms

**Goal:** mountains, valleys and coasts that look shaped by geology and water from a kilometre away and from one metre away. Added 2026-12-28. The track runs beside M9 and M10, and no other milestone waits for it.

**What there is** (checked in the code, 2026-12-28):

| Step | Today | Missing |
| --- | --- | --- |
| Noise | Gradient noise with a quintic fade, in double precision and the same on every processor | Simplex-type noise. It has no quintic fade: its corners fall off by themselves |
| Large shapes | Biomes in a row along the road, blended at their borders | Control maps for height, roughness and rock, remapped by curves |
| Domain warping | Only the borders between biomes are warped | One or two rounds on the landform itself |
| Octaves | fBm, and a ridged sum in which each octave is weighted by the one before | Octaves weighted by height and slope: sharp tops, smooth valley floors |
| Erosion | At cook time on the CPU: 20 rounds of stream carving, deposits, slides and soil creep on an 8 m grid, fed back by plant cover | Anything finer than 8 m |
| Overhangs | Meshes for sea arches, ledges and floating islands | Caves, and overhangs that belong to the terrain |

The 8 m grid is the main reason why mountains look smooth up close: gullies narrower than about 20 m cannot form, and noise fills in below.

**Rules for every TER gate:** terrain carries collision, roads, rivers and buildings, so the same seed and biome file give the same world on every machine. The landform changes with these gates, so each one looks at road, city, river beds and stored pictures again.

### Gate TER.1 — shapes

**Entry:** none.

- [ ] `curve` in the biome language: a piecewise cubic through given points that does not overshoot.
- [ ] Control maps for continent, erosion and ridge strength at a scale of kilometres. The mountains, forests and islands take their base height and roughness from them.
- [ ] `warp` in the biome language: one or two rounds, used by mountains and islands. An angle limit keeps slopes free of folds.
- [ ] `ridged` and `fbm` with weights by height and slope.
- [ ] `simplex` (OpenSimplex2, CC0) beside `noise`. Compare the directions in the spectrum of both, and keep it only if it shows less of the grid.

**Exit:** before and after from the same places, near and far. The world cooks in under 30 s, `m8` tests pass, and seeds repeat bit for bit on arm64 and x86-64.

### Gate TER.2 — fine erosion

**Entry:** TER.1.

- [ ] Refine the 8 m result to 2 m in tiles, and to 1 m near road and rivers, with seams that match.
- [ ] Two candidates on the GPU, side by side: droplets, and shallow water with sediment on a grid. Thermal slides go with either. The grid version shares its water steps with M9 and is the favourite, because droplets that write to one cell at once depend on their order.
- [ ] Same result everywhere: whole-number arithmetic for what is stored, or a CPU version that rebuilds damaged worlds. Today a damaged world is rebuilt from its seed on the player's machine, and floating-point results differ between GPUs.
- [ ] Streams found by the erosion can become M9 rivers, instead of two that are drawn by hand.
- [ ] Bands of hard and soft rock, so that ledges and gorges form.

**Exit:** no cell gains or loses material beyond a recorded error. A slope at 5 m distance shows gullies, scree and beds that the erosion made. Cook time, world size and streaming cost are recorded against today's, and the streaming budget of M8 still holds.

### Gate TER.3 — caves and overhangs

**Entry:** TER.1. A first use is planned: the ocean cavern under the [Meiro citadel](MEIRO_CITADEL_BLUEPRINT.md).

- [ ] A density field only where the biome file asks for it. Everywhere else the heightfield stays, which is far cheaper.
- [ ] Dual Contouring, which keeps sharp edges, compared with Marching Cubes on the same cave. Cooked to ordinary cluster meshes with collision, so nothing new runs during play.
- [ ] Openings in the heightfield that meet the cave mesh without a gap, in the picture and for bodies.
- [ ] Inside a cave: no rain, no sky light, no plants that need sun, darker fog, and water at its own level.

**Exit:** a walk from a slope through a cave to a sea cavern without a crack, a hitch or light from nowhere.

This is terrain made at cook time. Digging during play stays [closed](decisions/0004-svet-not-adopted.md) until a planned game needs it.

## QA — checks that miss less

Test tools, not engine features. This may run beside M9 and is worth doing early, because every later gate relies on it.

### Gate QA.1 — errors, pictures, labels and symbols

**Entry:** none.

**Today:** each test looks for the errors it knows about. Pictures are mostly compared by their average difference, which hides a small hole. 169 tests were registered on 2026-12-27, and one of them, just added, had no label and would have been left out of any run by label.

- [ ] An error or a Vulkan validation message that a test did not announce fails it, in the engine tests and in the players. The same for Qt warnings in SAGE·Lab's tests.
- [ ] Picture comparison that also looks at tiles of 8 × 8 pixels, and writes a picture of the differences when it fails. The checks of M7 and M8 move to it first; CPU.0 and CPU.1 use it from the start.
- [ ] A test fails when any registered test has no known label.
- [ ] A test lists the functions of the C11 interface that no test calls.
- [ ] A release build writes a linker map, and a test searches it for editor, database and Qt code inside the engine and player. Today only the libraries they load are checked, which misses code linked in statically.
- [ ] One JSON format for timings (mean, 95th and 99th percentile, per GPU pass) from the player and SAGE·Lab, and a tool that compares two of them. The players' own reports are the starting point.

**Exit:** each check is shown to catch a planted fault: a stray error, a wrong 8 × 8 tile in a 640 × 360 picture, a test without a label, an uncalled function and an SQLite symbol in the map. Whatever the checks then find in today's tests is fixed or listed.

### Gate QA.2 — developer mode and evidence runs

**Entry:** none. **Design:** [DEV_MODE_PLAN.md](DEV_MODE_PLAN.md).

**Today:** evidence comes from self tests in the build folder of one Mac, and long runs hold up the work. How SAGE2 behaves after an hour is not known.

- [ ] A build preset `dev`: optimised, with debug symbols and assertions, and `SAGE2_DEV_MODE`. A test shows that a normal release contains none of it.
- [ ] `sage2_player --collect RUN` with the runs `quick`, `timing` and `soak`, described in text files. It writes `run.json`, `timeline.csv`, `log.txt` and pictures as it goes, so that a crash or a freeze loses at most a second. The next start marks such a run as broken off.
- [ ] A run starts at 1280 × 720 and stops by itself after three frames in a row above 250 ms, when memory runs short, or when the device is lost.
- [ ] Driver name and version in `Sage2GraphicsInfo`, and in every run.
- [ ] `tools/check_evidence.py` judges one run with the limits of today's tests, and compares two.
- [ ] A **Developer** menu in SAGE·Lab, in that build only: start a run in a process of its own with a chosen driver, length and size, show what the driver offers, open the folder, pack a run.
- [ ] A folder that can be copied to another computer and run there, with nothing from the build machine in it.

**Rules:** nothing is uploaded. A run holds no user or computer name, serial number or foreign path. A collected run counts for a gate only after it was judged here, and never if its source was changed.

**Exit:** a one-hour `soak` started from the menu on the Mac is judged in the repository. A run that is killed half way is readable and marked. A planted slow frame, memory leak and validation message are each reported. The copied folder completes `quick` on a second computer. Windows and Linux count once they have run there.

### Gate QA.3 — explicit Vulkan on discrete cards

**Entry:** none for the first half; the RTX 2080 Ti machine for the second. **Why:** [what a Mac cannot show](#key-point-of-interest-what-a-mac-cannot-show).

*On the Mac, before more GPU passes are added:*

- [x] A resource that takes over memory in the render graph waits for the last use of that memory, for images and for buffers. The confirmed case is a test that failed before ([report](evidence/QA.3-SYNC-2026-12-28.md)).
- [x] Synchronization validation is on in every GPU test. Those with a device of their own prove it with a planted missing barrier ([report](evidence/QA.3-SYNC-2026-12-28.md)).
- [x] The streamed world also starts without validation layers, twelve times in `m9.player-start`. The layers give every object its own handle, and that hid a fault: about every third plain start hung in its first frame ([report](evidence/M9-PLANAR-REFLECTION-2026-12-28.md)).
- [ ] Barriers recorded by hand outside the graph are listed. Each moves into the graph or has a test.
- [ ] A developer build fills reused memory with a loud pattern first, so that nothing can live off what was there before.
- [ ] Validation on the GPU itself, for resources that shaders choose by index. It needs KosmicKrisp ([MAC.1](#gate-mac1--either-driver)).
- [ ] A list of all buffers that the GPU reads each frame, with size and kind of memory. The large ones move to video memory with a copy, the rest are justified.
- [ ] The memory budget is asked for and obeyed: `VK_EXT_memory_budget`, with a limit that can be set lower. The M8 flight holds with 6 GB in all, without a failed allocation.
- [ ] The extra compute and copy queues are either used, with the hand-over of resources written and tested, or no longer opened.

*On the RTX 2080 Ti, Windows and Linux:*

- [ ] All suites, with synchronization validation, and `quick`, `timing` and `soak` of [QA.2](#gate-qa2--developer-mode-and-evidence-runs). Pictures are compared with the Mac's.
- [ ] Time spent on copies to video memory and on reads over PCIe during the M8 flight, and what happens when video memory runs out.

*On an AMD card:* the same. There is no such machine yet, so AMD is unproven and is called that.

**Exit:** both halves pass on NVIDIA under Windows and Linux with no validation message, and each fault found there is traced to why the Mac did not show it. Until then no milestone counts as passed beyond macOS arm64.

## MAC — Vulkan drivers on the Mac

**Plan and facts:** [KOSMICKRISP_PLAN.md](KOSMICKRISP_PLAN.md). Khronos deprecated MoltenVK in 2026 and recommends KosmicKrisp, a conformant Vulkan 1.4 driver for Apple silicon with macOS 26 or later. May run beside M9. There is no second renderer: both are Vulkan 1.3 or later.

### Gate MAC.1 — either driver

**Entry:** none.

- [ ] `SAGE2_MAC_DRIVER` chooses MoltenVK or KosmicKrisp for a build and its tests, and the player can be started with either. MoltenVK stays the default.
- [ ] KosmicKrisp is taken from the LunarG Vulkan SDK 1.4.370, which is installed on the development Mac. Version, source revision and hash are pinned beside MoltenVK's, and the SDK's place is a setting, never a fixed path.
- [ ] The sampler LOD bias of ReShade effects, and every other difference, follows from what the driver offers and not from the operating system.
- [ ] The nine GPU tests share one helper that creates the device. They already share the one for validation.
- [ ] A fresh build folder finds a Vulkan loader that works beside an installed SDK. On 2026-12-28 it picked `/usr/local/lib/vulkan.framework`, which SDL cannot load.
- [ ] The Vulkan headers move to a version without `VK_KHR_portability_subset`, and SAGE2 still builds and runs on MoltenVK.

**Exit:** the GPU tests have run on each driver, one after the other, and every failure on KosmicKrisp is listed with its cause.

### Gate MAC.2 — evidence on both drivers

**Entry:** MAC.1; the first five lines of QA.2.

- [ ] `quick`, `timing` and a one-hour `soak` on each driver, collected by the developer mode, then `compare`.
- [ ] Shown whether KosmicKrisp's times for single passes are real. If so, the tests judge them.

**Exit:** on KosmicKrisp every GPU test passes with today's limits; no validation message, lost device or freeze; pictures agree or each difference is explained; the median frame is at most 5 % and the 99th percentile at most 10 % slower than on MoltenVK; memory does not grow during the hour; a start with an empty shader cache takes at most 1.5 times as long. Otherwise MoltenVK stays, and this gate is repeated with the next version.

### Gate MAC.3 — the switch

**Entry:** MAC.2.

- [ ] KosmicKrisp is the default on Apple silicon with macOS 26 or later. MoltenVK stays in the repository as a second opinion and for older macOS, and is no longer what shipped applications rest on.
- [ ] Decision record, and SEED, README, BOOTSTRAP and the setup script name both drivers.
- [ ] The export of [M11.6](#gate-m116--project-export-includes-p15) carries the driver that the application needs, with its notices.

**Exit:** all suites pass on the new default, and an application starts on a Mac that has no Vulkan SDK. If M11.6 is not there yet, that last check moves to its exit.

## CPU render workers

**Host tools track · entry M4 and M7 · [design and test fixtures](HEADLESS_RENDER_WORKERS_PROPOSAL.md).** Render scenes and replay shots on multicore Linux servers without a physical GPU. VROOOM supplies the Vulkan CPU implementation inside a worker. A coordinator distributes jobs across workers. This track is independent of LAB.11 video encoding and simulation servers.

- [ ] **CPU.0 · compatibility.** Pin the software ICD per worker process. Exercise the existing graphics ABI with a headless surface, nonzero extent and readback. Capture a 640 × 360 chart and textured occluder without a display server. Run VROOOM's own compute test first. Check device identity, orientation, depth, chart patches within two channel values and zero validation errors or warnings. Publish failed feature probes too.
- [ ] **Decision after CPU.0.** Compare time and cost per accepted frame with a GPU worker, then record whether to continue. If only presentation blocks a working renderer, propose a separate, versioned offscreen image target in the C11 ABI. A shader or descriptor failure needs a driver fix or another software driver, not an engine workaround.
- [ ] **Modes, in order.** Raster preview, then hybrid lighting with RT off, then the reference path tracer. Each worker publishes the modes it has passed and declines other jobs with the missing capability.
- [ ] **CPU.1 · useful batch.** Render eight Mori views and a second asset with immutable scene, camera, shader and seed inputs. Compare with hardware reference images. Reset history across independent cameras. Preserve shot order for temporal processing. Reordering independent jobs must not change their images. Record the RGBA8 transfer function.
- [ ] **CPU.2 · multicore.** Measure cold and warm runs at 1, 2, 4, 8 and 12 driver threads and compare worker counts under the same CPU and memory allocation, with at least 30 warm frames for each. Target ≥2× throughput at eight threads over one. Publish p50/p95, peak RSS, image error and cost per accepted frame.
- [ ] **CPU.3 · recovery.** Queue from Lab or CLI, lease work, cancel, retry at most twice and publish atomically. Jobs are versioned data: a worker never runs shell commands or project scripts from a job. A temporal shot stays on one worker from start to end. Kill a worker during a 100-frame two-worker batch. Accept exactly 100 complete frames, reject stale results and reproduce a restarted 30-frame temporal shot.

**Exit:** all four gates pass on a recorded CPU host. Keep software results separate from native GPU, hardware RT and cross-platform qualification.

Not included: HDR or EXR output, which needs a floating-point readback before tone mapping, and splitting one image between workers, which leaves seams in screen-space effects.

## NET — shared multiplayer

**Library and SDK track · [Tubular Net design](SHARED_NETCODE_PROPOSAL.md) · [NOISE COMPLAINT game roadmap](../projects/NoiseComplaint/ROADMAP.md).** Tubular owns the optional C99 session library and provider contracts for games using SAGE or SAGE2. Game projects choose their providers and own rules and authority decisions. SAGE2 owns integration tests for its SDK. No new engine transport or replication requirement enters M5–M11. Review first-class engine replication separately after M11 under [ADR 0002 §6](decisions/0002-hybrid-gpu-driven-architecture.md).

**Target developer experience across NET.1–NET.4.** A game supplies its schema, fixed tick, limits and callbacks, chooses a profile and calls host, browse or join. It polls bounded events and submits commands and snapshots. Keep four choices independent so selecting an inexpensive peer route, a LAN browser or a dedicated referee does not fork the gameplay code.

| Choice | First supported options | Boundary |
| --- | --- | --- |
| Discovery | Manual address, opt-in LAN DNS-SD over mDNS, private invite or server directory | Finding a service gives no authority or admission rights. |
| Connection | Simulated link, local unicast, direct Internet peer, budgeted relay, client-to-server | A relay forwards bytes. Projects may forbid paid fallback, cap it or require relay-only for privacy. |
| Authority | Player-hosted referee with a local seat, or the same rules in a headless dedicated process | P2P can retain one authority. Host departure ends the session initially. Defer live migration and peer lockstep until a title proves the need and recovery model. |
| Delivery and encoding | Reliable control, ticked input, sequenced snapshots and bounded bulk transfers. Raw payloads by default. | Optional Crunch profiles can change bytes on the wire without changing discovery, authority, game state or replay. |

**Not assigned to a gate:** bulk transfers, live host migration and peer lockstep. Each waits for a game that needs it. The API already defines a bulk channel that is off by default; when used, it has its own quota and never shares the control queue.

**Qualification.** NET.0 and NET.1 have run on macOS arm64 only.

- [ ] Repeat both on Linux x86-64 and Windows x64 when the test machine arrives, and compare the transcript digest `3604dc0168853c8c`.
- [ ] For every later profile, record versions, topology, seed, CPU time, allocations, join time, late inputs and transferred bytes. State which profiles were qualified and which were not.

### NET.0 — upstream agreement and portable API

- [x] Resolve Tubular §17 through [D11](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/docs/decisions/D11-net-providers.md). The optional `tubular::net` target depends only on Core. Host networking lives in separately selected adapters. Crunch retains its independent TC3 pilot.
- [x] Publish the [C99 session API](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/modules/tubular_net/include/tubular/net.h) and test C and C++ consumers. Cover version checks, peer generations, caller buffers, provider capabilities, injected time, local counters, bounded memory and typed errors. Net queues no messages in this revision. Providers own queue limits and signal backpressure.

**Passed locally on macOS arm64** at Tubular `509d110`. The [NET.0 report](evidence/NET.0-2026-12-26.md) records the standalone consumers, disabled builds and scope. Callback fixtures exercise the ABI. Simulated delivery, live providers and SAGE bindings remain separate gates.

### NET.1 — reusable session and simulation tests

**Entry:** NET.0.

- [x] Implement the deterministic test link (`providers/sim_link`), time synchronization, peer generations, sequence wrap, reliable control, redundant commands, snapshot history, interpolation and reconciliation hooks (`modules/tubular_net/include/tubular/net_sync.h`). Games validate commands and choose missing-input policy. Provide examples (`samples/net`) that require no custom socket or retry loop.
- [x] Supply separate SAGE v1 C (`adapters/sage/tubular_sage_net.*`) and SAGE2 .NET 10 (`adapters/sage2/`) bindings. Keep v1 platform types in its adapter. Verify C layout and lifetime across CoreCLR reload and Native AOT. Use the same package in a headless consumer without Qt, SQLite or graphics.

**Passed locally on macOS arm64** at Tubular `00c3859`. The [NET.1 report](evidence/NET.1-2026-12-26.md) records the clean-archive verification, 183/183 C99/JIT/AOT ABI parity checks, 3-cycle collectible ALC reload, matching transcript digest (`3604dc0168853c8c`) across C99, SAGE v1 C and SAGE2 .NET 10 (JIT, reload and Native AOT), zero steady-state allocations, 3-tick (50 ms) outage recovery, p99 0.104–0.188 µs/endpoint/tick on the 36,000-tick 2-peer impaired workload, and 8-peer slow-reader saturation with 100% healthy control preservation. Linux, Windows, KUMO runtime and live sockets (NET.2+) remain separate gates. NOISE COMPLAINT can now run its R2 simulated races.

### NET.2 — local play and discovery

**Entry:** NET.1. Deliver direct addressing first, then optional discovery.

- [ ] Provide the session wrapper over the C99 API with the first two presets, offline test and LAN host. Join returns a pending operation with a deadline and cancellation. Show the resolved settings and cost policy before connecting.
- [ ] Agree on protocol, game build, content identity, tick rate and message limits before the simulation starts. A refused peer gets a reason the player can act on.
- [ ] Run loopback and two-machine LAN sessions using explicit endpoints. Provide a low-cost listen host. Advertise and browse compatible games through local DNS-SD/mDNS with expiry, duplicate-name handling and interface selection. Advertise only once the host is listening, and never publish player identity or tickets. Keep manual join available when multicast is blocked.

**Exit:** complete five two-machine sessions without Internet connectivity using the SDK sample. Join both ways, remove stale listings, reject incompatible peers, reconnect with fresh state and verify clean host loss. The same application runs with discovery removed. Controlled UDP fixtures confer no public Internet qualification.

### NET.3 — online peers and relay policy

**Entry:** NET.2 and a reviewed provider for authenticated, encrypted public connections.

- [ ] Provide a private invite and rendezvous adapter, direct connectivity checks and optional relay service. Evaluate a maintained WebRTC data channel provider with ICE, STUN and TURN. Support direct-only, explicit bounded fallback and relay-only. Expose resolved route, failure reason and service usage.
- [ ] Document host trust, congestion control, rate and queue limits, admission, address privacy and operational costs. Apply service-side quotas. No embedded credentials, implicit paid service or cryptography of our own. Public play also needs a reviewed policy for abuse and for each platform's rules.

**Exit:** across two networks demonstrate direct play, forced relay, relay disabled, quota exhaustion, invalid invite, interruption and clean shutdown. Record setup latency, direct success rate, relayed bytes and session cost. Verify direct-only spends zero relay bytes and relay-only never attempts a direct player route.

### NET.4 — dedicated hosting and reuse

**Entry:** NET.1 and a qualified connection provider. Use NET.2 unicast for the local dedicated test. Public operation requires the NET.3 security and service checks.

- [ ] Run the same authority code in a listen host and a dedicated process with no local seat. Expose ready, accepting, draining and stopped states. A draining host refuses new games and lets active ones finish within a deadline. Allow direct join without a fleet service. Add an allocator only for deployments that request one.
- [ ] Package optional providers independently with source examples and a compatibility matrix. Verify the SAGE and SAGE2 adapters consume the same protocol without sharing engine internals.

**Exit:** replay the same accepted command log in both hosting profiles with identical authoritative outcomes. Verify a second game-independent workload, headless startup, capacity rejection, draining and failure reporting. Publish CPU, bandwidth, memory and latency per peer. Keep game rules outside Tubular and transient engine handles out of the wire format.

### NET.5 — conditional Crunch adoption

**Entry:** representative NET.2 traffic and a real Tubular TC3 codec. No other gate waits for NET.5.

- [ ] Compare raw, LZ4 and dictionary Zstd including framing, held-out data and packet loss. Negotiate profiles and dictionary identity. Keep bounded, independently decodable packets and raw fallback. Never reinterpret damaged compressed input as raw.

**Exit:** retain a codec only for classes saving ≥15% of measured traffic with bit-exact results, unchanged gameplay outcomes and p99 encode/decode ≤20/10 µs near 1.2 KB on documented hardware. Publish negative results and keep raw delivery if the trial loses.

## OPT — optional modules

Not scheduled, and no other gate waits for them. Each starts only when a scene or project needs it, and costs nothing when unused.

### OPT.1 — portals, mirrors and 3D skyboxes (P6)

**Entry:** M10.2 and M10.5.

- [ ] Bounded recursive views in the render graph with oblique near planes under Reverse-Z.
- [ ] Portal-aware rays and movement that keep speed and camera steady; 3D skybox scenes.

**Exit:** a room with a mirror, a portal corridor two or three levels deep and a 3D skybox render with 0 validation errors, and a ray and a thrown object pass through correctly.

### OPT.2 — video playback (P13)

**Entry:** M10.4 (audio clock) and M10.5 (render-to-texture).

- [ ] AV1 or VP9 in WebM through a permissively licensed decoder (`dav1d` or `libvpx`), off by default in the build. No FFmpeg.
- [ ] Streamed decoding on the job system into a texture usable full-screen or in the world.

**Exit:** a test clip plays with less than one frame of audio drift and bounded memory, and passes all three sanitizers.

## Adopted proposals

The first three proposals were adopted on 2026-12-25. The next four were added on 2026-12-26 and compared with the gates again on 2026-12-27. The Basalt proposal was added on 2026-12-27, in part. This roadmap decides SAGE2 scope, sequencing and exit checks. The design documents supply implementation detail. External projects decide their own scope and release dates.

| Proposal | Items | Gate |
| --- | --- | --- |
| [SurrealEngine parity](SURREAL_ENGINE_PARITY_PROPOSAL.md) | P1 crash reporter, P2 console and input | M10.1 |
| | P5 character controller, P7 timers and states | M10.2 |
| | P4 audio additions | M10.4 |
| | P10 render-to-texture and sprites, P11 HDR output | M10.5 |
| | P14 perception and links; its narrative package | M10.6; M11.2 |
| | P15 command line; quad view; pack files | LAB.5 and M11.1; M11.4; M11.6 |
| | P9 travel and saves | M11.2 |
| | P8 camera rails, P12 in-game UI | M11.3 |
| | P3 live inspection | M11.4 |
| | P6 portals, P13 video | OPT.1, OPT.2 |
| [C# language server and templates](CSHARP_LSP_AND_TEMPLATES_ROADMAP.md) | L0, L1, L2, L3, L4, L5 | LAB.1, LAB.2, LAB.3, LAB.4, LAB.5, LAB.6 |
| [Project and IDE](SAGELAB_PROJECT_IDE_PROPOSAL.md) | W0, W1, W2, W3 | LAB.3, LAB.4, LAB.5, LAB.7 and LAB.8 |
| | W4, W5, W6 | LAB.9, LAB.10, LAB.11 |
| [Reference projects](REFERENCE_PROJECTS_PROPOSAL.md) | Volume accuracy; fixed clock and command replay; rig compatibility; mesh reports; optional comparison tools | M9; M10.1; M10.3; M11.1; experiments below |
| [Project builds and devices](LAB_BUILD_AND_DEVICE_PROPOSAL.md) | B0–B1, native runner and D0–D2 | LAB.12, LAB.13 and the M11.6 artifact manifest |
| [Headless render workers](HEADLESS_RENDER_WORKERS_PROPOSAL.md) | VROOOM compatibility, batch rendering, CPU scaling, recovery | CPU.0–CPU.3 |
| [Shared multiplayer](SHARED_NETCODE_PROPOSAL.md) | Tubular Net API, adapters, session presets and optional Crunch | NET.0–NET.5 |
| [Basalt comparison](BASALT_ENGINE_GAP_PROPOSAL.md) | BG1 control by agents | Read-only trial below, then LAB.18 |
| | BG2 test checks | QA.1; full component scene in M11.2 |
| | BG3 component table and file versions; BG7 `.meta` files and prefab overrides | M11.2; M11.1 and M11.2 |
| | BG4 lock, Play on a copy, shared undo | LAB.4, LAB.14, LAB.18 |
| | BG5 export checks | M11.6; symbol check in QA.1 |
| | BG6 editor sizes, contrast, held exposure | LAB.4, LAB.14; Qt warnings in QA.1 |
| | BG8 script errors, readable sound, timings | M10.2, M10.4, QA.1 |

SurrealEngine is a reference for behaviour only; no code is copied from it.

**Basalt, changed or left out.** It is an MIT-licensed C++20 engine; its ideas are taken over, its code is not. The audit's own list of exclusions stands (NVRHI, Lua, Dear ImGui, downloads while configuring, exceptions in the engine). Beyond that:

- **No web server with a key in a file** for agent control. The LAB rules allow no secret on disk, and SAGE·Lab links only Core, Gui and Widgets of Qt. A local socket does the same job with less to defend. It is off by default, not on.
- **Agent control waits** for LAB.14, because playing tick by tick and the shared undo list are what make it useful, and for the read-only trial.
- **No conversion of scenes to JSON.** They are versioned text already; the step-by-step upgrade applies to that.
- **No component table before M11.2.** Few engine components are saved so far, and prefabs decide what it must hold.
- **No repository skills, random test order or replaceable clock for now.** `AGENTS.md` covers the first; the other two are added when a test needs them.

### Reference experiments with adoption criteria

Use the [reference survey](REFERENCE_PROJECTS_PROPOSAL.md) for fixture definitions, source revisions and thresholds. These experiments can inform a gate without reopening M7 or requiring another runtime library.

| Where | Experiment and decision |
| --- | --- |
| Now, before M11.1 | Trial the geometry report on one Kaidō hard-surface item, one Mori tree with foliage cards and a deliberately damaged LOD. A clean rerun repeats the numbers exactly. A 5 cm pivot shift, a missing material and a zero-area face each name the part at fault, and deliberate card edges pass. Review the matched front, side and three-quarter views separately. Pass on both collections before M11.1 adopts it. |
| M7 regression tests and M11.5 import | Compare 10,000 identical rays with Embree, opaque silhouettes with OSPRay and linear HDR denoising with OIDN. Separate proxy approximation, materials and temporal artifacts. Retain offline comparisons only if they catch a discrepancy missed by existing tests. |
| M9 surfaces and M10.5 effects | Replay one authored wheel pass with cosmetic tracks enabled and disabled. Require identical driving results. Try decals and particles first. Defer a bounded granular patch until a visual defect warrants it. |
| After LAB.3 | Trial a read-only MCP stdio adapter for existing project metadata and reports. Restrict it to an approved project. Retain it only if it serves a workflow beyond CLI JSON. No builds, runtime listener or project code execution. |

### Diggable terrain trial (Svet)

**Closed 2026-12-27: not adopted.** No planned game needs digging, and two steps were left unfinished. The notes stay and the code is deleted; it remains in Git at `330eb01`. Unticked steps below are not pending work. [Decision](decisions/0004-svet-not-adopted.md).

[Svet](https://github.com/IgorKonovalov/Svet) is a Rust voxel engine, MIT or Apache-2.0. Only its world crate, `svet-world`, is of interest: it has no dependencies and no graphics code, and it applies edits deterministically. Its renderer, physics, audio and networking overlap SAGE2's own and stay out. The review on 2026-12-27 read its code and documents but ran nothing, so every speed it states is still to be measured.

The trial lived in its own folder with its own build script. The engine, SAGE·Lab and the default build gain no Rust and no new dependency. Stop at the first step that fails, and record why.

- [x] **Wrap.** Pin `v0.101.0` (`c72c9f0ee73e`) and write a small C11 interface: create, dig a sphere, read a chunk, list changed chunks, save, load, destroy. No Rust panic or Rust-owned memory crosses it. A C program uses it under ASan. Passed on macOS arm64, 2026-12-27: [evidence](evidence/SVET-WRAP-2026-12-27.md).
- [x] **Repeat.** Replaying one log of 10,000 digs gives the same world hash twice on macOS arm64, and again on x86-64 once that machine exists. Record the bytes per dig. Passed on macOS, 2026-12-27: 16 bytes per dig, and the same hash from an x86-64 build under Rosetta. A real x86-64 machine is still to come. [Evidence for steps 2 to 4](evidence/SVET-STEPS-2-4-2026-12-27.md).
- [x] **Show.** Turn one dug chunk into a SAGE2 mesh with matching Jolt collision. A body dropped into the hole lands on its floor. Passed 2026-12-27.
- [ ] **Measure** in a release build on macOS: 100 digs of 1 m radius take under 2 ms of CPU time, and one dig reaches the new mesh and collision within 50 ms off the frame thread, without a frame over budget. Record memory for a 256 m square area. The CPU side passed 2026-12-27: 0.84 ms per 100 digs (slowest batch 1.49 ms), 37 ms at worst from dig to swapped-in mesh and collider with four workers, 95 MB of voxels. **Still open:** the cost of uploading and drawing, because SAGE2 cannot yet replace a mesh in a running scene.
- [ ] **Look.** Compare the dug surface beside ordinary SAGE2 terrain. Its voxels are 5–10 cm cubes, so decide whether smoothing them looks right. If not, compare `vendor/godot_voxel`, which stores smooth surfaces but is tied to Godot. Compared 2026-12-27: cubes clash with the terrain at 10 and 5 cm. Smoothed voxels fit it, if the terrain keeps its own surface and voxels draw only what was dug, so `godot_voxel` need not be compared. **Still open:** agreement on the pictures. Speed and collision of the smoothed surface are not measured. [Evidence](evidence/SVET-LOOK-2026-12-27.md).
- [x] **Decide.** Adopt only if every step passes and a planned game needs digging. It would then become an optional module under OPT, behind the C11 interface so another store can replace it, with edits sent through the Tubular session as commands. Otherwise keep the notes and delete the code. Decided 2026-12-27: not adopted, code deleted.

Known risks: one maintainer, an API that may break in any minor release, and a C interface the project itself has declined, so SAGE2 would maintain the wrapper.

## Host DCC authoring bridge (bounded M11 precursor)

Saltimbocca's process-isolated Blender asset import and `Sage2SceneApi` preserve
scene hierarchy, source units and per-primitive PBR material bindings, hydrate
validated collider/LOD/property metadata, and retain imported bundles through
scene save/reopen. See [the integration contract](DCC_IMPORT.md) and
[verification evidence](evidence/DCC-2026-12-23.md). This does not promote M11,
implement runtime NeDO/DLSS, or assert NVIDIA/Linux/Windows qualification.

## Evidence and change control

Keep acceptance artifacts under `docs/evidence/` for every milestone gate.
Each report records the source revision, commands, dependency/tool revisions,
OS, GPU/driver, required features, content hash, test totals, timings, peak
memory, and known gaps. Do not report absent, skipped, fallback or inherited
v1 tests as passed. Sanitizer results and performance captures are separate runs.

- [NET.0 report](evidence/NET.0-2026-12-26.md) covers the optional Tubular session ABI and standalone consumers.
- [NET.1 report](evidence/NET.1-2026-12-26.md) covers the deterministic simulated link, impaired network conformance suite, and SAGE/SAGE2 bindings.
- [bootstrap report](BOOTSTRAP.md): initial import observations.
- [M0.1 report](evidence/M0.1-2026-12-15.md): native C++23 core & C11 ABI.
- [M0.2 report](evidence/M0.2-2026-12-15.md): dual-mode C#/.NET 10 hosting & reload proof.
- [M0.3 report](evidence/M0.3-2026-12-15.md): live Vulkan 1.3+ player & SAGE·Lab Qt6 verification.
- [M1 report](evidence/M1-2026-12-15.md): qualified Look-Dev showcase, moving-camera review, and timings.
- [M2 report](evidence/M2-2026-12-15.md): qualified Roslyn SourceGen, editor-only SQLite cooker, Jolt Physics, and MarbleCourse authoring/export loop.
- [M3 report](evidence/M3-2026-12-15.md): qualified BVH viewport picking, GPU selection outlines, 3D gizmo with undo, and playable Native AOT SDL3 runtime.
- [M4 report](evidence/M4-2026-12-21.md): qualified Hillaire physical atmosphere LUTs, triangular-PDF dithering, RMF spline extrusion, pure C++23 TrueType GPU vector text & 2D SDF overlays, and live SDL3/Qt6 showcases.
- [M5 report](evidence/M5-2026-12-22.md): qualified Chase-Lev JobSystem, parallel EnTT phases, Jolt job bridge, Vulkan 1.3+ Sync2 RenderGraph with VMA transient aliasing, hardware GPU timestamps, Chrome Trace profiler & C11 Telemetry ABI.
- [M6 report](evidence/M6-2026-12-22.md): qualified 20M-poly GPU-driven Visibility Buffer, Cluster-DAG 64 KiB streaming pages with active cold/LRU VRAM eviction, Two-Pass Reverse-Z Hi-Z culling, HW/SW rasterization with adaptive compute micro-displacement, and clustered PBR decals.
- [M7 report](evidence/M7-2026-12-22.md): qualified toggleable Hybrid Lighting (`RT_OFF ↔ RT_ON ↔ REFERENCE_PT` with 0 GPU reallocations), 16×9×24 clustered firelights, 3-cascade CSM, DDGI Chebyshev probes, GPU SAH Proxy BVH RT shadows/reflections/GI, lobe-demodulated SVGF, Halton TAA/ACEScg, PBR validator, and PSNR/SSIM oracle.

No Linux/Windows cross-platform pass is asserted until M5 records actual runs on those hosts.
The frozen v1 backlog in `legacy/sage/` remains available as algorithm and numerical-test reference; it never creates automatic dependencies or delivery promises for SAGE2.
