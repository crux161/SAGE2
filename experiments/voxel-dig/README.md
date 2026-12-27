# Diggable ground trial

Svet's voxel store, `svet-world`, behind a small C11 interface. This is the trial described in
[the roadmap](../../docs/ROADMAP.md#diggable-terrain-trial-svet). SAGE2 does not build, load or
depend on it.

```bash
python3 experiments/voxel-dig/build.py
```

The script needs `cargo` (1.97 or later) and `clang` or `gcc`. It downloads the Svet version in
`pin.json` (21 MB) into `.cache/svet`, checks its hash, builds the library and tests it from C.
Add `--rust-asan` to check the Rust code with AddressSanitizer too; that needs a nightly toolchain.

- `include/voxel_dig.h`: the interface. It names no implementation, so another store can replace this one.
- `src/lib.rs`: the wrapper.
- `tests/voxel_dig_test.c`: compares every voxel with a plain copy dug by brute force.

Things to know before building on it:

- Voxels are z-up; SAGE2 is y-up. The mesher has to convert.
- Svet's public interface cannot insert a saved chunk. Loading generates the ground again and puts the
  dug chunks in place of the generated ones.
- A saved world uses Svet's chunk format, which carries a version number. A newer Svet may refuse old saves.
- All chunks stay in memory. Svet can stream them, but this interface does not expose that yet.
