# ADR 0001 — SAGE2 architecture and ownership

Status: accepted direction from [SEED.md](../../SEED.md), 2026-12-15.
Implementation status: M0.1 native core/ABI v1 and M0.2 managed execution are
implemented and tested on macOS arm64. Vulkan and Qt remain planned. The implemented
[ABI contract](../ABI.md) records layout, ownership and lifetime decisions;
[M0.1 evidence](../evidence/M0.1-2026-12-15.md) records the passing native gate;
[M0.2 evidence](../evidence/M0.2-2026-12-15.md) records native/managed parity and
the dual-mode host. [SCRIPTING.md](../SCRIPTING.md) specifies the implemented reload protocol.

## Hourglass boundary

```mermaid
flowchart TD
    Game["C# gameplay: CoreCLR dev / Native AOT shipping"] --> ABI["Versioned C11 ABI: POD + Cdecl function tables"]
    Lab["SAGE·Lab: Qt6 Widgets / MPL-2.0"] --> ABI
    ABI --> Engine["C++23 engine: EnTT + AssetRegistry + AssetPools"]
    Engine --> Renderer["Vulkan 1.3+: volk + VMA"]
    Lab --> Cooker["Editor-only SQLite + offline cooker: M2"]
    Cooker --> Manifest["Flat binary manifest + cooked assets"]
    Manifest --> Engine
```

C++ owns entity/asset allocation and destruction. C# holds 64-bit handles;
the editor uses the same public C interface. Private engine C++ headers and
RTTI-dependent types never cross into Qt or managed code. The player owns
window/input and the host lifecycle. C++ holds the shared game function table.

## Engine target policy

Require C++23 without compiler extensions. Use headers, forward declarations
and PCH, not modules. Apply restrictions with
`target_compile_options(sage2_engine PRIVATE ...)`, never global flags:

- Clang/GCC: `-fno-exceptions -fno-rtti`.
- MSVC: `/EHs-c- /D_HAS_EXCEPTIONS=0 /GR-`.

Use `std::expected<T,E>` internally and map failures to explicit integer
`Sage2Result` values at C entry points. Third-party targets retain their own
flags; compatible dependency configuration must not force Qt into the engine's
subset. Header-only libraries instantiated in the engine must compile under
the engine restrictions. Keep `<iostream>`/`<ranges>` out of hot paths; prefer
spans, mdspan where supported, and `std::print`/`std::format`. Use the pinned
`{fmt}` fallback when the selected libc++/no-exceptions combination requires it.

## Entities, assets and stable identity

EnTT owns the scene through `entt::basic_registry<std::uint64_t>`. Entity IDs
round-trip losslessly through `Sage2Entity`; this does not make an EnTT entity
an asset handle or a durable identity. Validate EnTT entity versions at every
ABI operation and define the invalid entity constant in M0.1.

Three asset tiers remain separate:

| Tier | Owner | Data / operations |
| --- | --- | --- |
| Persistence/cook | Editor and offline tools, M2 | SQLite GUIDs, hashes, dependencies and search; emit flat manifest |
| Load time | Engine | Flat open-addressing `uint64_t GUID → Sage2AssetHandle` map, using unordered_dense |
| Frame time | Engine | Typed contiguous `AssetPool<T>` storage; components carry direct generational handles |

The asset-handle encoding is `slot | (generation << 24) | (type << 56)`:

| Bits | Width | Meaning |
| --- | --- | --- |
| 0–23 | 24 | Pool slot index |
| 24–55 | 32 | Slot generation |
| 56–63 | 8 | Asset type tag |

Reserve handle zero as invalid and type zero as invalid. Before indexing,
check the expected type, index bound, occupancy and generation. Increment the
generation on slot reuse. Retire a slot rather than wrap the generation and
resurrect an ancient handle. The bit layout represents a capacity, not a
promise of that many resident assets. Type tags distinguish mesh/texture/
material/shader handles; they do not independently identify an engine instance.
Define pools/handles as owned by one engine lifetime, and reject use after
world/engine teardown according to a tested lifetime policy.

M0.1 resolves cross-world/recreated-engine aliases by issuing fresh generations
from a shared nonwrapping process source, and uses numeric lifetime tokens for
engine access. The initial combined lifetime creation budget is 2^32−2;
exhaustion returns an explicit capacity error. See [ABI.md](../ABI.md) for this
tradeoff and pointer-borrow rules. No handle is valid after engine-library unload.

Rendering extracts `registry.view<Transform, Renderable>()` and resolves typed
slots directly. No frame-loop GUID hashing or name lookup. Durable scene and
asset references use GUIDs; do not serialize transient entity/pool handles.
Keep any v1 content conversion in offline tools with versioned input/output.

## C11 ABI design obligations for M0.1

Create `include/sage2/sage2_abi.h` with C linkage guards and an explicit Cdecl
macro for relevant native toolchains. Use fixed-width integers, plain POD
structs, sized UTF-8 slices and opaque handles. Avoid native `bool`, STL,
exceptions, C++ classes, Qt types, implicit string terminators and owning
allocators across the boundary.

Both `Sage2EngineApi` and `Sage2GameApi` begin with `uint32_t abi_version` and
`uint32_t struct_size`. Define version negotiation and minimum recognized size
before dereferencing optional fields. Publish `_Static_assert` layout/offset
checks compiled as strict C11, native C++ checks, and managed `sizeof`/offset
checks for every supported architecture. Do not freeze x64/arm64 layouts by
assuming they also apply to an unsupported 32-bit host.

Engine table operations cover logging, entity/transform access, asset lookup
and timing. Game callbacks cover init/shutdown/update/fixed_update. Specify
status values and out-parameter failure behavior. Inputs are borrowed only
for the call; strings use caller-owned `(const char* data, uint32_t len)`.
Use caller-owned output buffers or documented scoped borrowed views. No side
may free another side's memory.

Bulk unmanaged spans are valid only for the explicitly documented borrow
interval. Do not retain them over a structural mutation, asset reload, frame
boundary or ALC reload. Start with an owner-thread contract for mutation;
worker access requires a separate documented safe operation. The editor's
Vulkan extension may transport C-compatible opaque/borrowed native handles,
but must not expose C++ renderer objects or transfer their ownership.

## Managed execution and reload

Shared game/bindings target .NET 10 with `IsAotCompatible`,
`EnableTrimAnalyzer`, and `EnableAotAnalyzer` enabled. Use generated metadata
rather than runtime reflection. Every unmanaged pointer and export names
Cdecl explicitly. Shared gameplay sources build in two modes:

| Mode | Host | Lifetime |
| --- | --- | --- |
| Development/editor | C++ hosts CoreCLR through hostfxr; `Sage2.Host` lives in default ALC | Game lives in a collectible ALC; host is development-only |
| Shipping | Native AOT C export, initially a shared native library | No CoreCLR bootstrapper, dynamic game ALC or reflection dependency |

Reload is a quiescent transition, never an asynchronous library overwrite:
stop invoking callbacks; call game shutdown; clear **all** native game-table
pointers; release managed roots/tasks/delegates; unload ALC; run bounded GC/
finalizer cycles and verify its WeakReference dies; load the replacement and
negotiate its API before resuming. A failed unload or new init reports an
explicit failure with a safe paused state. Exact recovery behavior is an
M0.2 implementation decision to test. M2 must also quiesce physics callbacks.

## Vulkan and editor surface ownership

The sole renderer is Vulkan 1.3+, including the MoltenVK portability route on
macOS. Use volk with raw Vulkan C headers and VMA. Enable dynamic rendering,
Synchronization2 and the descriptor indexing features/limits the renderer
actually needs. Account for features promoted to core; extension-name presence
alone is not a capability test. Fail with a useful diagnostic on unsupported
devices; do not add another backend to pass a test.

Reverse-Z starts at M0.3: near depth 1, far 0, clear 0 and
`VK_COMPARE_OP_GREATER_OR_EQUAL`; projection, shadows, bias and reconstruction
must agree. Portability enumeration needs its extension and instance flag;
enable the device portability subset when present. Check descriptor binding
limits and both `descriptorBindingPartiallyBound` and `runtimeDescriptorArray`.
Record actual MoltenVK features rather than assuming desktop parity.

Validate the SDL3 swapchain before Qt. The engine creates/owns the Vulkan
instance/device; hosts supply their required instance extensions before
creation. Qt adopts the existing instance, creates its Vulkan `QWindow`
surface, and embeds the window through `createWindowContainer()`. Obtain the
surface from `QVulkanInstance::surfaceForWindow()`. Agree on surface ownership,
present hooks, teardown ordering and a common Vulkan loader when implementing
the thin C11 editor extension. Never reinterpret a Qt `winId()` as a surface.

## Licensing and dependency boundary

Original runtime/SDK work is Apache-2.0; original `editor/sagelab/` files are
MPL-2.0. Third-party snapshots retain their own license texts. Keep runtime
dependencies permissive and editor dependencies separate. SQLite is an
editor/offline-tool dependency beginning in M2, never an engine/player link.

SAGE·Lab uses only dynamically linked Qt6 Core, Gui and Widgets. CMake must
reject a non-shared Widgets target. No QML, Qt Quick or the forbidden modules
listed in SEED. Consult the actual distribution's module and third-party
notices; the [Qt licensing documentation](https://doc.qt.io/qt-6/licensing.html)
confirms that several optional modules have GPL-only open-source licensing.
Shared linking is one required safeguard, not a complete redistribution
compliance claim. M0.3 packaging must include applicable notices/license texts,
source or source-offer obligations, and user replacement/relinking provisions
for the actual distributed Qt binaries and any modifications.

Implementation references: [Qt's adopted Vulkan instance API](https://doc.qt.io/qt-6/qvulkaninstance.html)
and [Microsoft's Native AOT deployment documentation](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/).
These are live references; retain tool/version-specific findings with gate
evidence. [vendor/manifest.json](../../vendor/manifest.json) fixes current source
pins. A pin establishes provenance, not tested integration.
