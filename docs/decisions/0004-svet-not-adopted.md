# ADR 0004 — Do not adopt Svet's voxel store

Status: decided 2026-12-27 by the rule set in the [roadmap trial](../ROADMAP.md#diggable-terrain-trial-svet).
Svet v0.101.0 (`c72c9f0ee73e`), macOS arm64 only.

## Decision

SAGE2 gains no diggable terrain module now. The notes stay and the trial code is deleted. The rule was to adopt
only if every step passed **and** a planned game needs digging. Neither is true.

| Condition | Finding |
| --- | --- |
| A planned game needs digging | **No.** [NOISE COMPLAINT](../../projects/NoiseComplaint/ROADMAP.md) races on a fixed road. [Meiro](../MEIRO_CITADEL_BLUEPRINT.md) has caverns and overhangs, but they are built in advance. No gate in the roadmap asks for ground that changes during play |
| Wrap, Repeat, Show | Passed. A real x86-64 machine was not tried |
| Measure | **Not finished.** The CPU side passed for cubes. Upload and drawing could not be measured, because SAGE2 cannot replace a mesh in a running scene |
| Look | **Not finished.** Smoothed voxels fit the terrain and plain cubes do not. The owner's agreement on the pictures was not recorded, and the smoothed surface has no speed or collision results |

Svet did not fail: nothing in the trial ruled it out. The missing game decides this on its own, so finishing the
open measurements would not change the result.

## When to look again

When a planned game needs players to change the ground. Start with what does not depend on Svet: replacing terrain
in a running scene. Then finish Measure and Look with the smoothed surface.

## The code

It is in Git at commit `330eb01`, under `experiments/voxel-dig`. To bring it back:

```bash
git checkout 330eb01 -- experiments/voxel-dig
```

This needs that commit to stay in history, so do not squash it away when merging.

## Lessons to keep

- Let the terrain keep its own surface, and draw only the dug part from voxels, smoothed. Use 5 cm voxels if small digs matter.
- Svet is z-up and SAGE2 is y-up.
- A dig can uncover faces in the chunk next door, so that chunk needs rebuilding too.
- Build chunks on several workers. One thread alone took 84 ms at worst on dug-up ground, over the 50 ms limit.
- The voxels are small but their meshes are not: 95 MB against 1,660 MB for a 256 m square. Meshes must be streamed.
- Svet cannot insert a saved chunk through its public interface, and its save format is versioned, so a newer Svet may refuse old saves.
- Dug ground also needs its own material, dark holes without ray tracing, and holes in the distant terrain.
- Risks that remain: one maintainer, an interface that may break in any minor release, and a C wrapper SAGE2 would maintain alone.

Evidence: [step 1](../evidence/SVET-WRAP-2026-12-27.md), [steps 2 to 4](../evidence/SVET-STEPS-2-4-2026-12-27.md),
[step 5](../evidence/SVET-LOOK-2026-12-27.md).
