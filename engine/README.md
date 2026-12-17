# Native engine core — M0.1

`sage2_engine` is a C++23 shared library. Its public interface is the
[versioned C11 ABI](../include/sage2/sage2_abi.h); consumers link `SAGE2::Engine`
and include only the public `include/` tree.

- `src/assets.hpp`: flat GUID registry, 24/32/8 typed generational pools,
  CPU resource records and nonwrapping identity allocation.
- `src/scene.hpp`: EnTT 64-bit scene, Transform/Renderable and bulk reads.
- `src/engine.cpp`: owner-thread engine lifetime and C ABI function tables.

Compile restrictions are private to the engine target. EnTT/unordered_dense
remain unmodified pinned dependencies. No SQLite, Qt or graphics runtime is
linked. Assets contain CPU metadata at this gate; Vulkan resources begin in
M0.3. See the [ABI contract](../docs/ABI.md),
[verification report](../docs/evidence/M0.1-2026-12-15.md) and [roadmap](../docs/ROADMAP.md).
