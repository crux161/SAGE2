# Build integration

`m01` builds the C++23 shared core and native tests. `m01-sanitize` adds
ASan/UBSan to engine and test targets on Clang/GCC. `bootstrap` sets
`SAGE2_BUILD_CORE=OFF` and remains compiler-free. C11/C++23 are required with
extensions off. Engine no-exceptions/no-RTTI options are PRIVATE; neither test
consumers nor dependency targets inherit them. `m01.build-policy` audits actual
compile commands, public C exports and binary imports.

`m02` adds pinned .NET 10 SDK discovery, locked managed restores/AOT publishing,
and the headless dual-mode player. Configuration remains network-free; builds
can restore locked packages. See [SCRIPTING.md](../docs/SCRIPTING.md). Native
sanitizer qualification remains separate from the managed runtime build.

Only the pinned local EnTT and unordered_dense sources are integrated now.
No configuration downloads occur. Keep third-party tests/examples/modules off.
The engine enables EnTT's atomic type registration locally for independent
owner-thread engines. A small standard-header PCH is engine-private.

For later milestones: fastgltf must receive locked `simdjson::simdjson` and
`simdutf::simdutf` targets with both `FASTGLTF_DOWNLOAD_*` options disabled.
Jolt's `OVERRIDE_CXX_FLAGS` must be off. Qt must keep its own target policy and
use only the shared Core/Gui/Widgets modules through the C11 ABI.
