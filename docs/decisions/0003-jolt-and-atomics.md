# ADR 0003 — Keep Jolt; take ideas, not code, from Atomics

Status: accepted by the project owner, 2026-12-25 (proposed 2026-12-24). The project owner asked what [Atomics Physics Engine](https://github.com/ncmmusicproductionz-del/AtomicsPhysicsEngine) could bring as an alternative to Jolt, possibly for certain cinematics.
Read, not built or run: commit `d736b41f36df2f95a90258b8bec81aa27a796485` (v1.10, MIT). Paths below are inside that repository unless they link to ours.

## Decision

Jolt stays the only physics library. Atomics is neither linked nor run beside it. Three of its techniques are worth rewriting in Slang: two for M9 and one for cinematics.

## Why it cannot replace Jolt

Atomics is a Windows game that is one week old (first commit 2026-12-17), not a library with an interface.

| | Jolt, as we ship it | Atomics |
|---|---|---|
| Bodies | Thousands, on our job system | 224, fixed (`native/beach/shaders/bodies.glsl:5`) |
| Finding pairs | Broadphase layers | Every body tests every other (`body.comp:878-893`) |
| Shapes | Mesh, height field, hull, compound | One distance formula per shape; no meshes |
| Joints, motors, ragdolls, vehicles | Yes | No |
| Fast bodies | Continuous collision available | Speed is capped at 40 m/s (`body.comp:967`) |
| Results | On the CPU in the same tick, `double` positions | On the GPU, read back later |
| Repeatable | Documented, with limits | Not claimed; seeded from the clock |
| Platforms | All of ours | Win32 window, sound and build script only |

[ADR 0002](0002-hybrid-gpu-driven-architecture.md) section 6 also requires gameplay physics that a headless host can step. Bodies that live only on the GPU cannot meet that. The code throws C++ exceptions, which the engine forbids.

We use little of Jolt so far: boxes, spheres and capsules, with sleeping switched off ([physics.cpp](../../engine/src/physics.cpp)). For destruction, joints and buoyancy, the nearer gain is to use more of it.

## What to take

| Technique | Where it helps | How |
|---|---|---|
| Shallow water that carries momentum (`water.comp`, 173 lines) | M9 shorelines and rivers | Write our own in Slang. SAGE v1's `sage_swe.h` uses the same kind of solver on the CPU and is the reference to test against |
| Spray that takes water from the grid and gives it back; heights in fixed point; tiles that sleep (`splash.comp`, `tiles.comp`, `common.glsl:245-284`) | M9 exchange between water tiers, conservation tests, hibernation | Restate the idea |
| A moon that breaks up as a function of time and a seed (`doom.glsl`) | Cinematics | See below |

Do not copy `gas.glsl`: some of its constants look like public snippets used without credit. Nothing in Atomics improves on the M9 plans for clouds, fog or wind.

## Cinematics: breaking the moon or the island

`doom.glsl` is not a simulation. It places 22 pieces of a ball by the number of seconds since the blast, so the shot can be scrubbed, reversed and rendered again identically. That property is what a cinematic wants.

For the Castle of the Hollow Moon the shader itself does not fit, because it assumes a ball seen from outside. Instead:

1. Cut the island mesh into Voronoi pieces once, offline.
2. Drive the pieces by curves of time and seed.
3. Where pieces must hit each other or land, give them convex hulls in Jolt held by fixed constraints that break under load, then bake the motion.

None of this is built yet.

## What would change this

- Atomics publishes its water and sand as a portable library with headless tests.
- Ground that can be dug and flows becomes gameplay. Jolt does not cover that, and Atomics would then be a reference for our own solver.

## Not verified

Its speed figures are the author's, on an RTX 3050. Its shaders were not compiled for MoltenVK. The scan for borrowed code rests on recognition, not on traced sources.
