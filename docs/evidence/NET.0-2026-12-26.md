# NET.0 · Portable session contract

**Passed locally on macOS 27.0 (26A428), arm64.** Tubular commit
`509d110a8c463191ddf4ab109bd3c42dc1f9ae52`, tree
`7bcd3c0a96ea9ee7270dcceacbb9f4264701f313`. The
[decision](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/docs/decisions/D11-net-providers.md)
and [validation report](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/docs/net0-validation.md)
also live in the sibling checkout at `../tubular/docs/`.

From SAGE2, retest the committed source independently of the development tree.
Use Apple Clang 21.0.0, CMake 4.5.1 and Ninja 1.13.2. No engine build, GPU,
driver, assets, external services or managed runtime are required.

```sh
mkdir -p build/net0
d=$(mktemp -d "$PWD/build/net0/export.XXXXXX")
git -C ../tubular archive 509d110a8c463191ddf4ab109bd3c42dc1f9ae52 | tar -xf - -C "$d"
cmake -S "$d/tests/net_consumer" -B "$d/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$d/build"
/usr/bin/time -l ctest --test-dir "$d/build" --output-on-failure
```

Both standalone consumers passed. The C99 client ran in 0.13 s and the C++17
host in 0.07 s. Total CTest time was 0.20 s. The timed command reported
12,632,064 bytes maximum RSS. This includes the test runner and does not
measure per-session memory or throughput.

In the sibling build, Forge passed 10/10 CTests and the separate ASan/UBSan
run passed 9/9. Net-disabled builds passed 8/8 with Forge and 7/7 without.
The Net archive referenced only Core allocator functions and `memcpy`.
Both KUMO consumer objects cross-compiled. No target execution, hosted CI,
Linux or Windows qualification is claimed.

The tests use local callbacks. NET.1 still owns the simulated link, impaired
delivery and engine bindings. NET.2 starts live LAN testing. No race or
engine integration gate changes here.
