# SAGE2 C11 ABI v1 — M0.1 contract

The public interface is [sage2_abi.h](../include/sage2/sage2_abi.h). It compiles
as strict C11 and C++23; only this header is needed by a native consumer. M0.1
implements the native core; [M0.2](SCRIPTING.md) adds C# mirrors and dual-mode
script hosting. Vulkan and Qt remain M0.3 work.

## Discovery and layout

Call `sage2_get_engine_api(SAGE2_ABI_VERSION, sizeof(Sage2EngineApi), &api)`.
V1 requires the complete known table. A mismatched version returns
`SAGE2_ERROR_ABI_VERSION`; an undersized output returns
`SAGE2_ERROR_BUFFER_SIZE`. A larger caller buffer is accepted, but only the
known 136 bytes are written; trailing bytes remain untouched. Every failed
operation leaves output parameters/buffers unchanged.

Foreign config/game tables must provide a readable eight-byte version/size
prefix. The engine checks that prefix before reading any other fields. V1
requires the complete config or game table, accepts trailing extensions, and
ignores unknown trailing fields. This is size negotiation within v1, not
permission to change existing offsets. Breaking changes require a version bump.

All function pointers use explicit Cdecl. Both tables start with two uint32
fields, `abi_version` and `struct_size`. Status codes are int32, asset/log types
are uint32, and handles/GUIDs are uint64; no compiler-sized enums or native
bools cross the interface. Layout assertions cover sizes, alignment and field
offsets in both C11 and C++. Only naturally aligned **64-bit x64/arm64** hosts
with 8-bit bytes and binary32/binary64 scalars are supported. Packing pragmas
that change these layouts fail compilation.

| Record | Bytes | Alignment |
| --- | --- | --- |
| `Sage2StringView` | 16 | 8 |
| `Sage2Vec3`, `Sage2Quat`, `Sage2Transform` | 12 / 16 / 40 | 4 |
| `Sage2Renderable`, `Sage2AssetData` | 16 | 8 |
| `Sage2AssetInfo` | 40 | 8 |
| `Sage2Timing` | 24 | 8 |
| `Sage2EngineConfig` | 32 | 8 |
| `Sage2EngineApi` | 136 | 8 |
| `Sage2GameApi` | 48 | 8 |

`Sage2GameApi` declares init, shutdown, update and fixed_update callbacks with
opaque game-owned user data. `sage2_validate_game_api` checks its version,
size and mandatory callback presence. It does not call, adopt or host the
callbacks; [the M0.2 host](SCRIPTING.md) implements that lifecycle separately.
C# sizeof/alignment/offset parity now passes under both CoreCLR and Native AOT;
the engine table remains unchanged. Development-host control uses the separate
`sage2_host_abi.h` C11 extension, also covered by parity tests.

## Engine lifetime and threading

Use `api.create(&config, &engine)` with v1 config version/size and positive
`max_entities` and `max_assets_per_type`. The latter is at most 2^24; the
entity bound is less than UINT32_MAX, whose EnTT index is reserved. Bounds
limit growth but do not eagerly allocate that many elements. The engine owns
all entities, assets and containers. `api.destroy(engine)` releases them.

`Sage2Engine` is a process-local numeric token, not an address. Tokens never
repeat during an engine-library lifetime. Calls with zero, a destroyed token
or an unknown token return `SAGE2_ERROR_ENGINE`. Copied function tables remain
usable for new engines while the library stays loaded. Never unload the
engine library while a table/call/engine is live.

Each engine is confined to its creating thread, including reads and teardown.
A call from another thread returns `SAGE2_ERROR_THREAD` without mutation.
Independent engines can belong to different threads: the engine-token table
is synchronized, generations are atomic, and engine-private EnTT configuration
uses `ENTT_USE_ATOMIC` for type registration. This is not a concurrent ECS or a
claim of thread-sanitizer qualification.

An optional log callback and its user pointer are borrowed until destroy.
The callback runs synchronously on the owner thread, without the engine-token
table lock. It may reenter the API, including destroying its engine; the
in-flight borrow stays alive until the callback returns. Neither native nor
foreign callbacks may propagate exceptions across the ABI. Recoverable
validation, missing-data, capacity and lifetime errors use `std::expected`
internally and explicit status codes at the boundary. Standard-container
allocation exhaustion is not a recoverable status path in this no-exceptions
core; sufficient process memory is a precondition and allocation failure is
fatal/unsupported. There is no tested out-of-memory recovery claim.

## Entities and transforms

EnTT owns `basic_registry<std::uint64_t>` with Transform and optional
Renderable components. The ABI entity is the exact EnTT ID; no 32-bit narrowing
or mapping table is used. Newly created entities have an identity transform.
Transform writes copy all values, reject non-finite components and an all-zero
quaternion, and preserve the caller's nonzero quaternion/scale exactly. They
do not normalize rotations or prohibit mirrored/zero scales.

Entity operations check EnTT's full entity/version pair. Destroy removes its
components and allows index reuse with a fresh version. Stale, foreign-world
and fabricated IDs fail with `SAGE2_ERROR_HANDLE`. The invalid entity is
UINT64_MAX (EnTT's null/tombstone representation), not zero.

`transforms_read` accepts flat caller-owned entity/output arrays. Count must
not exceed the engine entity bound. Zero count accepts null arrays. It checks
all IDs before writing any outputs, so one stale ID leaves the entire output
unchanged. Input/output extents must be valid, naturally aligned and disjoint.
No caller buffer is retained, adopted or freed.

The internal renderer can extract `registry.view<Transform, Renderable>()`
directly. `renderable_set` validates live mesh and material pool handles before
storing them. Destroying an asset invalidates its handle but does not walk the
scene and erase references: an existing Renderable may contain a stale handle.
Every later renderer pool access must validate it and skip/report the missing
resource. Slot reuse must never silently substitute another resource.

## Asset identity and pools

`asset_create` copies CPU metadata (byte size and opaque numeric user tag) into
one of four distinct typed pools: mesh, texture, material, shader. These are
M0 records, **not loaded GPU resources**. The GUID must be nonzero and unique
across all four types in one engine. Duplicate GUIDs return
`SAGE2_ERROR_ALREADY_EXISTS` without replacing the original. Destroy removes
the GUID mapping as well as the pool value; reusing a GUID creates a new handle.

The load-time registry is an `ankerl::unordered_dense::map<uint64_t, handle>`.
`asset_find` hashes only the GUID, checks the requested type and verifies the
stored handle is live. `asset_get_info` and native typed pool lookups decode the
handle and perform direct array access without GUID hashing or string lookup.

Asset handles use bits 0–23 for slot, 24–55 for generation, 56–63 for type.
Zero is invalid. Lookup checks type, bounds, occupancy and generation before
reading a value. Pool erase runs the value's destructor and returns the slot
to a free list; it never compacts other slots or changes their handles. Slot
storage is a contiguous vector of optional typed values plus generation/free
metadata. Growth can move storage, so native pointers returned by a pool are
borrowed only until mutation. The public ABI returns copies into caller memory.

M0.1 uses one monotonically increasing **process-lifetime generation source**
shared by all entities and all pools/engines. This makes same-slot IDs unique
across worlds and teardown/recreation without reducing the 24/32/8 layout or
adding frame-loop hashing. Values 0 and UINT32_MAX are reserved (the latter
is an EnTT tombstone version). The explicit initial limit is **2^32−2 successful
entity/asset creations per loaded engine-library lifetime**, combined across
worlds/types. After exhaustion, creation returns `SAGE2_ERROR_CAPACITY` rather
than wrapping. Destruction and reads remain available. Standalone pool tests
also exercise maximal-generation slot retirement. This policy trades that
finite lifetime allocation budget for unconditional stale/cross-world safety;
revisit it if measured workloads need more churn. Handles do not survive
process restarts or unloading/reloading the engine library.

## Status and data ownership

| Status | Meaning |
| --- | --- |
| `SAGE2_OK` | Operation succeeded |
| `SAGE2_ERROR_ARGUMENT` | Invalid/null argument, reserved field, transform, type request or bound |
| `SAGE2_ERROR_ABI_VERSION` / `BUFFER_SIZE` | Version mismatch / too-small known record or table |
| `SAGE2_ERROR_NOT_FOUND` | Missing GUID or optional Renderable |
| `SAGE2_ERROR_HANDLE` | Invalid, stale, empty, out-of-range or foreign-world entity/asset handle |
| `SAGE2_ERROR_ASSET_TYPE` | A live/requested resource has the wrong type tag |
| `SAGE2_ERROR_ALREADY_EXISTS` | GUID already registered |
| `SAGE2_ERROR_CAPACITY` | Configured pool/entity bound or identity space exhausted |
| `SAGE2_ERROR_THREAD` / `ENGINE` | Wrong owner thread / invalid engine lifetime |

When more than one precondition fails, do not depend on error precedence.
Invalid arbitrary memory addresses are outside this in-process ABI contract;
version/size checks do not validate the caller's memory permissions.

UTF-8 strings are borrowed `(const char* data, uint32_t len)` slices, not
C strings; embedded NULs are preserved and no terminator is needed. The caller
supplies valid UTF-8 bytes; the logger passes them through without encoding
validation. `data == NULL` is accepted only for length zero. Reserved fields
must be zero. Callbacks must copy any bytes they keep after returning.

`advance_time` records a finite nonnegative host delta, increments a uint64 tick
and accumulates double simulation time. `timing_get` returns a copy. No wall
clock, scheduling or game callback is implied by advancing time in M0.1.
SQLite, Qt, .NET and Vulkan are not linked by this gate.

## World field bus

[sage2_fields_abi.h](../include/sage2/sage2_fields_abi.h) (version 4, `sage2_get_fields_api`; version 2 added clouds, version 3 the sea, version 4 rivers and poured water) holds the weather. `Sage2WeatherState` is
authoritative: it moves only with `physics_step` and `weather_advance`, and an engine that is given a copy continues identically, so it
can go into a save or to another player as it is. `water_sample` belongs to that side too: height, slope and speed of the sea and the rivers follow from the
world's seed and this state alone, dynamic bodies float on the same surface, and a host without a GPU gives the same answers. `impulses_add` and the GPU statistics are cosmetic and never change what `sample` returns. That includes `Sage2FieldImpulse.water_mps`: water poured near the camera is drawn and runs over the ground, but no body floats on it.
