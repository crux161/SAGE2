# NET.1 · Simulated sessions, impaired tests and SAGE/SAGE2 bindings

**Passed locally on macOS 27.0 (26A428), arm64 (Apple M4 Pro).** Tubular commit
`00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc`, tree
`5efef48cb0dc80752d6f7d1bf4be9f98d4da65eb`. The upstream
[validation report](https://github.com/crux161/tubular/blob/00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc/docs/net1-validation.md)
also lives in the sibling checkout at `../tubular/docs/net1-validation.md`.

From SAGE2, retested the committed Tubular archive independently without Forge,
using Apple Clang 21.0.0, CMake 4.5.1, Ninja 1.13.2, pinned `.NET SDK 10.0.405`
/ runtime `10.0.16` (`osx-arm64`), offline NuGet cache, and frozen SAGE v1
headers (`legacy/sage/include`). No SAGE2 engine build, Qt, SQLite, Vulkan,
driver or external network service is required.

```sh
rm -rf build/net1 && mkdir -p build/net1/src
git -C ../tubular archive 00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc | tar -xf - -C build/net1/src
cmake -S build/net1/src -B build/net1/out -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DTUBULAR_USE_FORGE=OFF \
  -DTUBULAR_SAGE_INCLUDE_DIR="$PWD/legacy/sage/include" \
  -DTUBULAR_DOTNET="$PWD/.cache/dotnet/dotnet" \
  -DTUBULAR_NUGET_CACHE="$PWD/.cache/nuget/packages"
cmake --build build/net1/out --parallel
ctest --test-dir build/net1/out --output-on-failure -V
```

## Verified results (13/13 CTests in clean archive; 14/14 with Forge + 12/12 ASan/UBSan in sibling build)

- **Cross-binding transcript parity:** C99 (`tubular_net_conformance`), SAGE v1
  C (`tubular_sage_net_test`), SAGE2 .NET 10 CoreCLR JIT, SAGE2 .NET 10 CoreCLR
  collectible `AssemblyLoadContext` reload (3/3 cycles, `GC_CYCLES=1` each,
  `LIVE_ALLOCS=0`), and SAGE2 .NET 10 Native AOT all produced the identical
  XXH64 digest `3604dc0168853c8c` on the 600-tick impaired scenario (seed
  `0x70B01A01`, 80 ms RTT ±15 ms jitter, 2% loss, 1% dup, 500 ms blackout,
  16-bit sequence wrap across `0xFFFF -> 0x0000`, duplicate control ID, and
  disconnect/reconnect stale-generation rejection).
- **ABI layout parity:** 183/183 size, alignment, offset and constant checks
  matched between C99 (`tubular_net_abi_layout`), CoreCLR JIT, and Native AOT.
- **Headless isolation:** `otool -L` on Native AOT `Tubular.Net.Conformance`
  and `libtubular_net_ffi.dylib` confirmed zero Qt, SQLite, Vulkan/MoltenVK or
  SDL3 linkage. `nm -u` on `libtubular_net.a` and `libtubular_net_sim_link.a`
  showed zero socket, malloc or OS calls.
- **36,000-tick 2-peer impaired workload** (60 Hz, 64 B inputs every tick,
  256 B snapshots every 3rd tick, 80 ms RTT ±15 ms jitter, 2% loss, 1% dup,
  500 ms blackout, reconnect + stale generation):
  - C99: p50 `0.083 µs`, p95 `0.146 µs`, p99 `0.188 µs` per endpoint per tick
    (target ≤ `500 µs`), `0` steady-state allocations, peak heap `469,672` B,
    full state restored in `3` ticks (`50 ms` ≤ `1 s`), `19/19` controls applied
    once, `0` stale commands accepted.
  - .NET 10 JIT (archived): p50 `0.042 µs`, p95 `0.083 µs`, p99 `0.104 µs` per
    endpoint per tick, `0` steady-state managed GC bytes, `0` native allocations.
  - .NET 10 Native AOT (archived): p50 `0.042 µs`, p95 `0.084 µs`, p99
    `0.104 µs` per endpoint per tick, `0` steady-state managed GC bytes, `0`
    native allocations.
- **8-peer + 1 slow reader workload:** bounded queues enforced (`16` msgs /
  `1,600` B peak outbound), `17,077` `BUSY` backpressure responses, `1,954`
  stale snapshots superseded, `100%` of healthy peers' control traffic
  preserved, `0` steady-state allocations, C99 p99 `0.315 µs`/ep/tick.

## Scope limits

Local macOS arm64 qualification only. Linux x86-64, Windows x64, KUMO runtime,
hosted CI, and live LAN/Internet transports (NET.2–NET.4) are not claimed.
NOISE COMPLAINT can now consume the NET.1 simulated link and .NET 10 binding
for its R2 simulated races.
