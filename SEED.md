# SAGE2 Bootstrap & Focused Roadmap — Implementation Brief

## Context
We are freezing SAGE v1 (C99) as a portable baseline and building **SAGE2** in a clean workspace. SAGE2 is a modern **C++23** game engine with a **C# (.NET 10 LTS)** gameplay scripting layer and a **Qt6 Widgets** editor (**SAGE·Lab**), connected by a strict **Hourglass C11 ABI**.

To avoid horizontal infrastructure sprawl, SAGE2 follows a **visual-polish-first roadmap** (inspired by tightly scoped modern engines like Detis and Anthrax-AI): we commit to a **single modern graphics API (Vulkan 1.3+)**, use proven off-the-shelf foundations (`EnTT`, `SDL3`, `Jolt`, `Qt6 Widgets`, and editor-only `SQLite`), and prioritize getting a single showcase scene to modern PBR/post-processing quality before adding secondary subsystems.

Your job is to scaffold the repository, lock in the C11 ABI waist and core architecture (`EnTT` + `AssetRegistry`/`AssetPool` + Vulkan 1.3+), write the initial `docs/ROADMAP.md`, and deliver a compiling, runnable **Milestone 0 vertical slice** across three sequential verification gates.

---

## Non-Negotiable Architectural Constraints

### 1. Core Engine (Bottom of Hourglass — C++23)
- **Standard:** C++23 (`CMAKE_CXX_STANDARD 23`, `CMAKE_CXX_STANDARD_REQUIRED ON`, `CMAKE_CXX_EXTENSIONS OFF`).
- **Strict Subset (Per-Target Only):**
  - Apply compiler restrictions strictly via `target_compile_options(sage2_engine PRIVATE ...)`—**never** globally via `CMAKE_CXX_FLAGS`, so Qt6 and third-party targets remain unaffected.
  - **Exceptions OFF:** `-fno-exceptions` (Clang/GCC) / `/EHs-c-` + `/D_HAS_EXCEPTIONS=0` (MSVC). Use `std::expected<T, E>` for error handling.
  - **RTTI OFF:** `-fno-rtti` (Clang/GCC) / `/GR-` (MSVC).
  - **No C++20 Modules:** Use standard headers, forward declarations, and precompiled headers (PCH).
  - **No `<iostream>` or `<ranges>` in hot paths.** Prefer `std::span`, `std::mdspan`, `std::print`/`std::format`, and designated initializers. *Fallback rule:* If `<print>`/`<format>` fail under `-fno-exceptions` or Apple Clang `libc++`, `{fmt}` is the sanctioned fallback.
- **ECS (`EnTT`):** Use `entt::basic_registry<std::uint64_t>` (MIT) to own the scene, transforms, renderables, lights, and cameras. Using 64-bit entity IDs ensures zero-cost, lossless alignment with `Sage2Entity` across the C11 ABI.

### 2. Asset Management (3-Tier Split — Zero DB in Runtime)
- **Tier 1 — Editor Persistence & Cooking (`editor/sagelab/`, deferred to Milestone 2):** SQLite lives *strictly* in SAGE·Lab and offline asset cooking (tracking GUIDs, source hashes, dependencies, and Qt Asset Browser search). Exporting dumps a flat binary manifest—the shipping runtime **never** links SQLite.
- **Tier 2 — Load-Time Resolution (`engine/`):** A cache-friendly flat hash table (e.g., `ankerl::unordered_dense::map<uint64_t, Sage2AssetHandle>`) maps `AssetGUID -> AssetHandle` once during startup or level load.
- **Tier 3 — Hot Frame Loop (`engine/`):** Contiguous generational `AssetPool<T>` arrays (`MeshHandle`, `TextureHandle`, `MaterialHandle`, `ShaderHandle`).
  - **Bit Layout (`uint64_t`):** `24-bit slot index` (16.7M slots) + `32-bit generation` + `8-bit AssetType tag`. The embedded type tag immediately catches cross-type handle misuse across the opaque C11/C# boundary.
  - `EnTT` components store the `uint64_t` handle directly, so the Vulkan renderer performs a single O(1) array lookup per frame with zero hashing and zero string comparisons.
- **Ownership Rule:** C++ owns all entity and asset memory. C# only holds lightweight `uint64_t` generational handles and accesses bulk data via flat unmanaged spans.

### 3. Single-API Modern Renderer (Vulkan 1.3+ / MoltenVK)
- **No multi-backend abstraction tax:** Target **Vulkan 1.3+ exclusively** (with MoltenVK on macOS). Do NOT build OpenGL or native Metal backends.
- **Foundation Libraries:** Use `volk` (meta-loader), `VMA` (Vulkan Memory Allocator), and raw C Vulkan headers (or `vulkan-hpp` strictly with `VULKAN_HPP_NO_EXCEPTIONS`).
- **Modern Vulkan Baseline:**
  - **Dynamic Rendering** (`VK_KHR_dynamic_rendering`), **Synchronization2** (`VK_KHR_synchronization2`), and **Bindless Descriptors** (`VK_EXT_descriptor_indexing`) from day one.
  - **Reverse-Z Depth:** Configure Reverse-Z (`1.0` near, `0.0` far, `VK_COMPARE_OP_GREATER_OR_EQUAL`) from day one for shadow and SSR precision.
  - **MoltenVK Portability:** Enable `VK_KHR_portability_enumeration` + `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR` on instance creation, and `VK_KHR_portability_subset` on device creation when present. Explicitly query `VK_EXT_descriptor_indexing` feature limits (`descriptorBindingPartiallyBound`, `runtimeDescriptorArray`) rather than assuming desktop parity.
- **Shader Pipeline:** Standardize on **Slang** (or **GLSL** compiled via `glslc` to SPIR-V if Slang is unavailable in the environment) so Milestone 1 live shader hot-reloading has a single compilation path.
- **Renderer-ECS Coupling:** Drive draw list extraction directly from `EnTT` views (`registry.view<Transform, Renderable>()`), resolving GPU buffers/textures through the Asset Pool.

### 4. The ABI Waist (Pure C11 — `include/sage2/sage2_abi.h`)
- Must compile cleanly as strict **C11** (no C++ constructs, no STL types, no name mangling).
- **Universal Boundary:** Both `sdk/csharp/` **and** `editor/sagelab/` talk to `engine/` through `sage2_abi.h` (or a thin C11 editor-extension header). SAGE·Lab must **not** include C++ engine headers across the RTTI/no-RTTI boundary.
- All cross-boundary types must be blittable POD structs (`LayoutKind.Sequential` on C#) or opaque `uint64_t` generational handles (`Sage2Entity`, `Sage2AssetHandle`).
- **Versioning & Layout Guardrails:**
  - Include `uint32_t abi_version` and `uint32_t struct_size` in both `Sage2EngineApi` and `Sage2GameApi`.
  - Enforce struct layout parity via C11 `_Static_assert` and C# `sizeof` assertions in CTest.
  - **String/Buffer Rule:** Pass UTF-8 strings as caller-owned `(const char* data, uint32_t len)` slices; never free memory across the ABI boundary.
- **Explicit Function-Pointer Tables:**
  - `Sage2EngineApi` (C++ -> C#/Editor): logging, EnTT entity/transform queries, Asset Pool handle lookups, timing.
  - `Sage2GameApi` (C# -> C++): `init`, `shutdown`, `update(float dt)`, `fixed_update(float dt)`.
- Explicit integer status codes (`Sage2Result`) mapped from C++ `std::expected` at the boundary.

### 5. Gameplay Scripting (Top of Hourglass — C# / .NET 10 LTS)
- **Single C# codebase, two execution modes** sharing `sage2_abi.h`:
  1. **Editor / Dev Mode:** C++ hosts CoreCLR via `hostfxr` and loads a tiny managed bootstrapper (`Sage2.Host.dll`) into the default `AssemblyLoadContext`. `Sage2.Host` manages loading/unloading `Sage2.SampleGame.dll` inside a collectible `AssemblyLoadContext` for hot-reload.
     - **Unload Handshake (CRITICAL):** To prevent pinning the collectible ALC, reload must follow: `game_api.shutdown()` -> C++ zeroes all `Sage2GameApi` function pointers -> `Sage2.Host` calls `alc.Unload()` + `GC.Collect()` loop -> load new `.dll`.
  2. **Shipping Mode:** Compiled via **.NET Native AOT** (`PublishAot=true`, `NativeLib=Shared` or `Static`) exporting C entry points.
- **Explicit Calling Conventions:** All unmanaged function pointers and exports must explicitly specify Cdecl: `delegate* unmanaged[Cdecl]<...>` and `[UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]`.
- **Day-1 AOT Guardrails:** Enable `<IsAotCompatible>true</IsAotCompatible>`, `<EnableTrimAnalyzer>true</EnableTrimAnalyzer>`, and `<EnableAotAnalyzer>true</EnableAotAnalyzer>`. No runtime reflection; design for Roslyn Source Generators.

### 6. Editor (SAGE·Lab — Qt6 Widgets, MPL-2.0)
- **Licensing Boundary (CRITICAL):** SAGE·Lab releases under **MPL-2.0**. To remain 100% LGPLv3-compliant with Qt6:
  - **Whitelist ONLY:** `find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)`.
  - **Dynamic linking ONLY:** Add a CMake `FATAL_ERROR` check verifying `get_target_property(_qt_type Qt6::Widgets TYPE)` equals `SHARED_LIBRARY`.
  - **Strictly FORBIDDEN:** Any GPLv3-only Qt modules (`Qt Quick 3D`, `Qt Qml Compiler`, `Qt Graphs`, `Qt Canvas Painter`, `Qt HTTP Server`, `Qt GRPC`, `Qt CoAP`, `Qt Lottie`, `Qt Network Authorization`) and **no QML / Qt Quick**.
- **Cross-Platform Viewport Embedding:**
  - Do **not** pass `QWindow::winId()` raw into Vulkan.
  - Instead, adopt the engine's `VkInstance` into a `QVulkanInstance` (part of `Qt6::Gui`, LGPLv3) via `setVkInstance()`, set `QSurface::VulkanSurface` on the `QWindow`, embed it via `QWidget::createWindowContainer`, and obtain the cross-platform `VkSurfaceKHR` (Win32, X11, Wayland, macOS `CAMetalLayer`) via `QVulkanInstance::surfaceForWindow()`.

---

## Focused Roadmap (Write to `docs/ROADMAP.md`)

Codify and enforce this three-milestone progression:

- **Milestone 0 — Bootstrap & Vertical Slice (Current Task):**
  - CMake/Ninja workspace, C++23 engine core with `EnTT` (`uint64_t`) + Flat Hash Table (`GUID -> Handle`) + Type-Tagged Generational `AssetPool<T>` (no SQLite in `engine/`), `sage2_abi.h`, dual-mode C# (`CoreCLR` JIT hot-reload + `.NET Native AOT`) smoke tests, and Vulkan 1.3+ clear/triangle swapchain in both `runtime/player/` (`SDL3`) and `editor/sagelab/` (`Qt6` `QWindow`).
- **Milestone 1 — Look-Dev Showcase (Visual Polish First):**
  - *Scope lock: No networking, no custom fluid solvers, no sprawling subsystems until one showcase scene (e.g., Bistro or a vertical-slice Meiro room) looks finished.*
  - **M1 Prerequisites:** Minimal glTF 2.0 loader (`fastgltf` + `stb_image`/`KTX2`) for scene ingestion before M2's asset cooker, plus a lightweight (~300–500 LOC) render pass / `Sync2` barrier scheduler.
  - Deferred PBR + IBL (with grazing-angle roughness / Oren-Nayar).
  - Contact & bounce grounding: GTAO, SSR, and screen-space indirect bounce.
  - Atmosphere & lighting: Cascaded Shadow Maps (soft filtered, Reverse-Z) + height/froxel volumetric fog.
  - Color pipeline: HDR -> AgX/ACES filmic tonemapping, bloom, auto-exposure, and TAA.
  - Live Look-Dev in SAGE·Lab: Real-time shader hot-reloading and G-buffer / render-target debug visualizers.
- **Milestone 2 — Gameplay & Authoring Loop:**
  - Roslyn Source Generator for C# script/inspector registration.
  - SQLite Asset Database and Asset Cooker inside `editor/sagelab/` feeding the Qt6 Asset Browser and emitting flat binary manifests for the runtime.
  - Jolt Physics integration + hot-reloadable C# gameplay loop.

---

## Immediate Deliverable: Milestone 0 Execution Order (3 Gates)

Execute sequentially and verify CTest passes at each gate before advancing:

### Gate M0.1 — Workspace, Core Data & C11 ABI
1. **Workspace & Build System (`CMakeLists.txt`, `CMakePresets.json`, `docs/ROADMAP.md`):**
   - Directory layout:
     - `engine/` (C++23 core, `EnTT`, `AssetRegistry`, `AssetPool`, Vulkan 1.3+ renderer, C11 ABI)
     - `sdk/csharp/` (`Sage2.Bindings`, `Sage2.Host`, `Sage2.SourceGen` stub, `Sage2.SampleGame`)
     - `runtime/player/` (standalone C++23 + `SDL3` player executable)
     - `editor/sagelab/` (Qt6 Widgets shell)
   - Enforce per-target `-fno-exceptions -fno-rtti` (and MSVC `/EHs-c- /D_HAS_EXCEPTIONS=0 /GR-`) on `engine/` targets only.
2. **Core Foundations (`engine/`):**
   - Wire `entt::basic_registry<std::uint64_t>` with `Transform` and `Renderable` components.
   - Implement `AssetRegistry` (flat open-addressing hash table mapping `uint64_t GUID -> Sage2AssetHandle`) backed by typed contiguous generational `AssetPool<T>` storage (`24/32/8` bit layout). Do **not** link SQLite into `engine/`.
   - Define `include/sage2/sage2_abi.h` with `abi_version`, `struct_size`, `_Static_assert` layout checks, `Sage2EngineApi`, and `Sage2GameApi`.
3. **Gate M0.1 Test:** CTest passes for `AssetRegistry`/`AssetPool` (including generation invalidation & type-tag mismatch) and `EnTT` transform round-trip.

### Gate M0.2 — Dual-Mode C# Script Host
1. Mirror `sage2_abi.h` 1:1 in `Sage2.Bindings` using `[StructLayout(LayoutKind.Sequential)]` and `delegate* unmanaged[Cdecl]<...>`.
2. Implement `Sage2.Host` (collectible `AssemblyLoadContext` loader/unloader) and `Sage2.SampleGame` (creates/updates an `EnTT` entity transform and queries an asset handle via `Sage2EngineApi`).
3. **Gate M0.2 Test:** CTest passes:
   - ABI struct size/offset parity check.
   - 60-tick headless smoke test via **Native AOT** (`runtime/player/`).
   - 60-tick headless smoke test via **CoreCLR (`hostfxr` + `Sage2.Host`)**, including an explicit **unload -> reload -> 60-tick** cycle verifying the collectible ALC unloads cleanly.

### Gate M0.3 — Vulkan 1.3+ Renderer & SAGE·Lab Shell
1. **Standalone Player (`runtime/player/`):** Bring up an `SDL3` window with a Vulkan 1.3+ (`volk` + `VMA` + `VK_KHR_dynamic_rendering` + `VK_KHR_synchronization2`) clear/triangle pass first to validate the renderer and MoltenVK independently of Qt6.
2. **Minimal SAGE·Lab Shell (`editor/sagelab/`):**
   - `QMainWindow` with dockable Scene Hierarchy, Asset Registry view, and Log panel—all querying the engine exclusively through the C11 ABI.
   - Central `QWindow` embedded via `QWidget::createWindowContainer`, adopting the engine `VkInstance` into `QVulkanInstance` and rendering the same Vulkan 1.3+ clear/triangle pass via `QVulkanInstance::surfaceForWindow()`.
   - Verify CMake enforces dynamic linking of **only** `Qt6::Core`, `Qt6::Gui`, and `Qt6::Widgets`.

### Final Deliverable — Verification Report
- Provide exact build and test commands (macOS/Linux/Windows).
- Confirm all CTest suites pass across M0.1, M0.2 (JIT + reload + Native AOT), and M0.3.
- Flag any Apple Clang `libc++` C++23 or MoltenVK Vulkan 1.3 extension caveats encountered.