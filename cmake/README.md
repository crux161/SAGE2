# Build integration — implementation starts in M0.1

The top-level bootstrap has no engine or third-party build targets. M0.1 must
enable C/CXX and introduce target-local compiler policy using C++23, C11 tests,
and `target_compile_options(sage2_engine PRIVATE ...)` for exceptions/RTTI.
Do not put restrictions in `CMAKE_CXX_FLAGS` or directory-wide options.

Consume pinned local sources in `vendor/`. Keep third-party examples, tests,
modules, installation and automatic downloads disabled. In particular, the
M1 fastgltf integration must provide `simdjson::simdjson` and
`simdutf::simdutf` from the locked snapshots and turn both
`FASTGLTF_DOWNLOAD_*` options off. Jolt's `OVERRIDE_CXX_FLAGS` must be off.
