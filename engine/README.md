# Engine — M0.1 onward

Planned C++23 engine implementation. No engine target exists yet. Follow
[M0.1](../docs/ROADMAP.md#gate-m01--workspace-core-data-and-c11-abi).

Own EnTT `basic_registry<std::uint64_t>`, typed generational AssetPools and
the load-time GUID registry here. Add Vulkan in M0.3. Apply no-exceptions and
no-RTTI options privately to engine targets. Runtime code must not depend on
Qt, SQLite, managed types, or the legacy SAGE build.
