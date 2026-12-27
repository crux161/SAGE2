# Diggable ground trial

Svet's voxel store, `svet-world`, behind a small C11 interface. This is the trial described in
[the roadmap](../../docs/ROADMAP.md#diggable-terrain-trial-svet). SAGE2 does not build, load or
depend on it.

```bash
python3 experiments/voxel-dig/build.py
```

The script needs `cargo` (1.97 or later), `clang`, `cmake` and `ninja`. It downloads the Svet version
in `pin.json` (21 MB) into `.cache/svet`, checks its hash, builds the library and runs steps 1 to 3.

- `--deep` adds AddressSanitizer for the Rust code (needs a nightly toolchain) and for the mesh and
  collision test. On an Apple silicon Mac it also replays the digs as x86-64 code, which needs Rust's
  `x86_64-apple-darwin` target and Rosetta.
- `--measure` adds step 4, about a minute. Leave the computer alone while it runs.

- `include/voxel_dig.h`: the interface. It names no implementation, so another store can replace this one.
- `src/lib.rs`: the wrapper.
- `tests/voxel_dig_test.c`: compares every voxel with a plain copy dug by brute force.
- `tests/repeat_test.c`: step 2, one log of 10,000 digs.
- `scene/`: steps 3 and 4. A separate CMake project that compiles the engine's own physics, job, BVH and
  cluster sources next to a mesher. It changes nothing in the engine.
- `look/`: step 5. `look.py` copies the engine into `build/`, adds `engine.patch` to the copy, and has its
  player draw dug voxel ground inside the streamed world, beside the ordinary terrain. macOS only; needs
  `build.py` first, slangc, the pinned MoltenVK and ImageMagick.

Things to know before building on it:

- Voxels are z-up; SAGE2 is y-up. `scene/chunk_mesh.hpp` converts.
- A dig can uncover faces in the chunk next door, so rebuild what `chunks_to_rebuild` names.
- Let the terrain keep its own surface and draw only the dug part from voxels, smoothed. Cubes clash with it.
- Build chunks on several workers. One thread alone misses the 50 ms limit on dug-up ground.
- Svet's public interface cannot insert a saved chunk. Loading generates the ground again and puts the
  dug chunks in place of the generated ones.
- A saved world uses Svet's chunk format, which carries a version number. A newer Svet may refuse old saves.
- All chunks stay in memory. Svet can stream them, but this interface does not expose that yet.
