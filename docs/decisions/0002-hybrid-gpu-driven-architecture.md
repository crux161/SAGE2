# ADR 0002 — Hybrid GPU-Driven Renderer, Toggleable RT GI & Open-World Architecture

Status: accepted direction ratifying post-M4 engine expansion for *Meiro*, 2026-12-22.
Supersedes: post-M2 "single static scene / pure compute path tracer" scope assumptions in [ROADMAP.md](../ROADMAP.md).
Preserves: every Hourglass C11 ABI, C++23 `-fno-exceptions -fno-rtti`, EnTT 64-bit, exclusive Vulkan 1.3+, zero-SQLite runtime, dual-mode C#/.NET 10, and LGPLv3-clean Qt6 Widgets constraint in [ADR 0001](0001-sage2-architecture.md).

## Context

Milestones 0–4 proved SAGE2's core architecture and delivered a Vulkan 1.3+ compute path tracer (`pathtrace.slang`), Jolt Physics integration, viewport authoring, Hillaire physical atmosphere LUTs, RMF splines, and GPU vector HUD overlays.

The target reference game (*Meiro*) requires a **massive, vertical, multi-biome open world** — rocky coastlines, dense forests, snowy mountains, dense Asian-inspired vertical cities with km-scale landmarks, battlefields, and **floating islands** — coupled with proximity-activated volumetric water, simulated volumetric fog, reactive cloth/hair/foliage, massive geometric density, and **real-time lighting that runs cleanly with Ray Tracing ON or OFF**.

A pure compute path tracer over a CPU-rebuilt SAH BVH cannot scale to tens of millions of dynamic open-world polygons, cannot evict/stream fine geometry dynamically at 60–144 Hz, and cannot operate with RT turned off. Conversely, classic fixed-function hardware tessellation (`TCS`/`TES`) collapses GPU efficiency on small triangles (2×2 quad overshading) and carries heavy portability overhead on MoltenVK and tile-based GPUs.

## Decisions

### 1. Primary Runtime Pipeline: GPU-Driven Visibility Buffer + Toggleable Hybrid Lighting

SAGE2 transitions its primary real-time renderer to a **GPU-Driven Visibility Buffer & Hybrid Lighting Pipeline** built exclusively on Vulkan 1.3+ (`VK_KHR_dynamic_rendering`, `VK_KHR_synchronization2`, Bindless Descriptors, Buffer Device Address, Reverse-Z):

```mermaid
flowchart TD
    subgraph Scene["Authoritative Scene & 3D World Partition"]
        ECS["EnTT 64-bit + LWC double/sector -> Camera-Relative GPU"]
        IO["Async OS I/O (io_uring / IoRing) -> Vulkan DMA Transfer Queue"]
    end

    subgraph Geom["GPU-Driven Geometry & Residency (RT-Independent)"]
        DAG["Offline Meshlet Cluster-DAG (64 KiB Pages) + VRAM Page Pool"]
        CULL["2-Pass GPU Compute Culling (Frustum + Cone + Prev/Cur Hi-Z)"]
        VIS["64-bit Visibility Buffer (HW Raster + Compute Micro-Tri Raster)"]
        DISP["Screen-Space Adaptive Compute Micro-Displacement"]
        SHADE["Material-Binned Deferred PBR + Clustered Decals"]
    end

    subgraph Sim["Unified World Field Bus (GPU Compute + Jolt)"]
        BUS["Shared 3D Wind/Velocity & Surface Wetness/Snow Clipmaps"]
        WATER["3-Tier Water: FFT Ocean + GPU SWE Shoreline + Proximity FLIP"]
        FOG["Temporal Froxel Volumetric Fog + Local Eulerian Velocity Field"]
        SOFT["GPU XPBD Cloth/Hair + Reactive Foliage"]
    end

    subgraph Light["Scalable Lighting Contract (Runtime RT Toggle)"]
        OFF["RT-OFF: VSM/CSM + Clustered Lights + GTAO/SSGI + Hi-Z SSR + SW Probes"]
        ON["RT-ON: VK_KHR_ray_query Area/Fire Shadows + Glossy RT + ReSTIR/DDGI"]
        TEMP["Motion Vectors + SVGF/ReBLUR Denoiser + TAA / TAAU (FSR)"]
        POST["M4 Hillaire Sky LUTs + ACEScg/OCIO + AgX + IGN Dither + Vector HUD"]
    end

    REF["M1 Compute Path Tracer (SAGE2_RENDER_MODE_REFERENCE_PT)"]

    Scene --> Geom
    Scene --> Sim
    BUS --> WATER
    BUS --> FOG
    BUS --> SOFT
    Geom --> Light
    Sim --> Light
    OFF --> TEMP
    ON --> TEMP
    TEMP --> POST
    REF -.->|"Ground-Truth PSNR / Look-Dev Oracle"| Light
```

- **Three Runtime Render Modes** exposed through the C11 ABI (`Sage2RenderMode`):
  1. `SAGE2_RENDER_MODE_HYBRID_RT_OFF`: GPU-driven Visibility Buffer, Virtual Shadow Maps / cached CSM, clustered many-light shading, GTAO/SSGI, Hi-Z SSR, and software-traced / dynamic radiance probes (DDGI-style surface cache). Runs at full gameplay simulation fidelity on any Vulkan 1.3+ GPU without hardware RT.
  2. `SAGE2_RENDER_MODE_HYBRID_RT_ON`: Runtime-toggleable upgrade over the exact same Visibility Buffer and scene data. Uses `VK_KHR_acceleration_structure` + `VK_KHR_ray_query` (with compute BVH fallback where hardware RTU is absent) to upgrade direct fire/area shadows, glossy reflections (rain-slicked surfaces, puddles, water, armor), and multi-bounce diffuse GI (ReSTIR GI / RT-updated DDGI), reconstructed via lobe-demodulated SVGF + shared motion vectors.
  3. `SAGE2_RENDER_MODE_REFERENCE_PT`: Retains the existing M1 Vulkan compute path tracer (`pathtrace.slang`) as a **Look-Dev & Automated Verification Oracle** to measure energy conservation and PSNR/SSIM parity of both `RT_OFF` and `RT_ON`.

### 2. Geometry Density, Vertex Eviction & Modern Displacement (§2 & §5 Strategy)

To support dense layered vertical architecture and micro-detail without fixed-function tessellation bottlenecks:

- **No Fixed-Function Hardware Tessellation (`TCS`/`TES`) in the Core Pipeline:** Avoid hardware tessellation shaders for general scene geometry due to 2×2 pixel quad overshading and cross-vendor/MoltenVK inefficiency.
- **Cluster-DAG Virtualized Geometry & Active VRAM Eviction:** Offline cooking partitions meshes via `meshoptimizer` into meshlets (≤ 64 vertices / ≤ 124 triangles) arranged in a monotonic screen-space-error DAG packed into fixed **64 KiB streaming pages**. The GPU records visible page requests into a residency feedback buffer; unused or distant high-LOD pages are **evicted from the bounded VRAM page pool** (freeing high-detail vertices rather than holding them resident) and streamed back via async DMA transfer queues when the camera approaches. Coarse root clusters and baked HLODs preserve km-scale landmark silhouettes (castles, towers, floating islands).
- **Two-Pass GPU Hi-Z Occlusion Culling:** Compute shaders cull instances and meshlets against the previous frame's Reverse-Z Hi-Z pyramid (Pass 1), rebuild the current Hi-Z pyramid, and re-test previously culled candidates (Pass 2) to eliminate occlusion pop-in with zero per-object CPU draw submission.
- **Hybrid HW/SW Visibility Rasterization:** Large clusters rasterize through standard Vulkan hardware pipelines (or mesh shaders where supported); sub-pixel micro-triangles route to a compute software rasterizer writing a 64-bit `VisibilityBuffer` (`depth | instance_id | cluster_id | tri_id`) to eliminate quad overdraw.
- **Adaptive Compute Micro-Displacement & Surface Detail:** Close-range hero masonry, rocks, and terrain evaluate height/displacement maps in a compute subdivision/displacement stage strictly within screen-space pixel error thresholds, complemented by layered triplanar/vertex material blending and single-pass clustered projected PBR decals.

### 3. 64-Bit Large-World Coordinates & 3D World Partition

- **Authoritative 64-bit World Space:** Scene positions (`EnTT`), physics (`Jolt` built with `JPH_DOUBLE_PRECISION`), streaming bounds, audio listeners/sources, AI navigation, and spatial queries operate in 64-bit precision (double or integer sector + local float).
- **Camera-Relative GPU Space:** Every frame, transforms, lights, particles, probe volumes, and temporal reprojection matrices are converted to `float32` relative to the active camera origin before GPU upload, eliminating precision jitter across multi-kilometer horizontal and vertical spans.
- **3D Streaming Volumes (Floating Islands & Verticality):** World Partition uses 3D spatial cells/strata (not a 2D-only X/Z grid) so floating islands, subterranean caverns, and towering vertical cities stream independently along all three axes. Terrain pairs 2.5D heightfield/clipmap surfaces with sculpted/voxel overhang geometry.

### 4. Unified World Simulation Bus ("Cooperating Signals")

Atmosphere, water, cloth, hair, foliage, and VFX read and write shared GPU clipmaps and C11 state structures updated at explicit Render Graph sync points:

- **`GlobalAtmosphereState`:** Timecycle ephemeris, biome weights, weather intensity (rain/snow/storm/lightning), and color-grading LUT blend weights driving M4's Hillaire LUTs and global lighting calibration (ACEScg working space).
- **`WorldVelocityFieldClipmap` (GPU 3D):** Combines directional wind, curl turbulence, and dynamic impulses (moving entities, vehicles, fire buoyancy, explosions). Consumed simultaneously by **Temporal Froxel Volumetric Fog** (with local GPU Eulerian advection), **GPU XPBD Cloth & Hair**, **Interactive Foliage**, **GPU VFX**, and **Water Ripples**.
- **`WorldSurfaceModifierClipmap` (GPU 2D/3D):** Encodes dynamic wetness/puddle depth, snow compression trails, heat/scorch maps, and foliage trample masks. Consumed simultaneously by PBR material response, Jolt surface friction, and spatial audio material tags.
- **Proximity-Activated 3-Tier Water:** Far-field GPU FFT spectral ocean + shoreline SDF damping; mid-field player-centered GPU 2.5D Conservative Shallow Water Equations (SWE) clipmap interacting with terrain and Jolt bodies; near-field **proximity-activated GPU Narrow-Band FLIP/PBF volume** that allocates/activates only inside active player/event bubbles via mass-conserving SWE ↔ particle exchange and hibernates cleanly outside range.

### 5. Target Hardware Profiles & Dormant KUMO Policy

- **Active Design Center (M5–M11):** Desktop **Vulkan 1.3+** on Linux/Windows (RTX-class / RDNA-class discrete GPUs with hardware `VK_KHR_ray_query`) and **Apple Silicon (MoltenVK / Vulkan 1.3+)** for day-to-day development and validation.
- **KUMO Dormant Policy:** Legacy SAGE v1's hard **128 MiB** KUMO VRAM limit was solely a first-light bring-up constraint imposed during KUMO's early, immature GPU driver and framebuffer state — not a permanent hardware specification. KUMO targeting lies **dormant** during M5–M11 so SAGE2's desktop GPU-driven architecture is never distorted by artificial first-light caps. When KUMO's GPU driver and framebuffer stack mature, SAGE2 will revive KUMO as an explicit quality/residency profile (adjustable VRAM page pools, `HYBRID_RT_OFF`, reduced froxel/water tiers) without rewriting the core engine.

### 6. Architectural Seams Preserved for Future Online Co-Op

Online multiplayer / co-op is **explicitly out of scope for M5–M11**, but four low-cost architectural invariants are enforced from M5 onward so co-op can be added later without engine surgery:

1. **Authoritative vs. Cosmetic Simulation Split:** Deterministic/authoritative gameplay simulation (Jolt rigid bodies, character traversal, AI state, health/damage, world progression) lives strictly separate from cosmetic client-local GPU simulation (proximity FLIP splashes, fog swirl, XPBD cloth/hair, foliage contact, decorative VFX). A future headless host/server must be able to step authoritative gameplay without running cosmetic GPU solvers.
2. **Multi-Source Streaming Foci:** The 3D World Partition and proximity simulation activation managers accept a dynamic list of streaming/activation focus positions (`std::span<WorldPosition64>`), never assuming a single hardcoded local camera.
3. **Stable Persistent Identity & Ownership Metadata:** Durable scene entities and prefabs carry persistent 128-bit GUIDs and explicit authority/replication-category metadata tags (`LOCAL_COSMETIC`, `AUTHORITATIVE_STATE`, `PERSISTENT_WORLD`) without serializing transient EnTT IDs or AssetPool handles.
4. **Input-Command Gameplay Boundary:** C# gameplay (`Sage2GameApi::fixed_update`) consumes structured per-player input command frames through the C11 ABI rather than polling raw global OS window state directly inside gameplay logic.

## Consequences

- **Positive:** Unlocks AAA open-world polygon budgets, streaming VRAM ceilings, unified physical world reactivity, and runtime RT ON/OFF scaling on a single modern Vulkan 1.3+ codebase while preserving all M0–M4 guarantees and the M1 path tracer as a quantitative visual oracle.
- **Tradeoffs:** Introduces offline meshlet/Cluster-DAG cooking complexity, requires a full Render Graph with explicit multi-queue synchronization and GPU profiling before M6 geometry lands, and increases shader/pipeline verification scope across Linux, Windows, and macOS/MoltenVK.
- **Enforcement:** Every milestone (M5–M11) must preserve the C11 ABI boundary, private engine `-fno-exceptions -fno-rtti`, zero-SQLite/Qt runtime linkage, Native AOT gameplay compatibility, and measurable per-pass GPU/CPU/VRAM acceptance evidence.
