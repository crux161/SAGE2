# SAGE2 roadmap

The canonical roadmap is [docs/ROADMAP.md](docs/ROADMAP.md), grounded in
[SEED.md](SEED.md), [ADR 0001](docs/decisions/0001-sage2-architecture.md), and
[ADR 0002](docs/decisions/0002-hybrid-gpu-driven-architecture.md).

- **Completed (macOS arm64):** Bootstrap, M0 (C++23/C11 ABI, dual-mode C#/.NET 10, Vulkan 1.3+ player & Qt6 SAGE·Lab), M1 (Look-Dev compute path tracer), M2 (Gameplay/Authoring loop + Jolt + SQLite AssetDB), M3 (Viewport picking, 3D gizmo, outlines & Native AOT playable runtime), M4 (Hillaire physical atmosphere LUTs, RMF splines & GPU vector HUD), and M5 (Chase-Lev work-stealing `JobSystem`, parallel EnTT phases, Jolt job bridge, Vulkan 1.3+ Sync2 `RenderGraph` with VMA transient aliasing, hardware GPU timestamps, Chrome Trace profiler & C11 `Sage2TelemetryApi` — 50/50 `m03` CTests + 13/13 ASan/UBSan + 13/13 ThreadSanitizer passing; Linux/Windows native host runs pending).
- **Ratified Post-M4 AAA Roadmap (M5–M11):** Engine scale/Render Graph/profiler (M5 — passed on macOS arm64), GPU-driven Visibility Buffer & virtualized geometry (M6), toggleable Hybrid Lighting + RT GI & temporal pipeline (M7), 64-bit Large-World 3D Partition & biome PCG (M8), unified simulation bus for reactive fog, 3-tier volumetric water & XPBD cloth/hair (M9), animation/audio/VFX/3D crowd AI (M10), and production authoring/DDC/prefabs/DCC/packaging (M11).
- **Next task:** M6 — GPU-Driven Visibility Buffer, Virtualized Geometry & Micro-Displacement.
