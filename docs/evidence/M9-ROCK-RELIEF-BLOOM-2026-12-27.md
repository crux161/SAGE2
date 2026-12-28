# M9, fourth slice: relief on rocks, and bloom

- **Date:** 2026-12-27. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build of the player. Nothing here has run on Linux, on Windows or on another GPU
- **Covers:** the first two open boxes of item 5 of [M9](../ROADMAP.md). M9 is not promoted
- **Code:** [`terrain_material.slangh`](../../shaders/terrain_material.slangh) (`rock_at`, `rock_color`), [`bloom.slang`](../../shaders/bloom.slang), [`bloom.cpp`](../../engine/src/render/bloom.cpp)

## Relief

![A bay with cliffs: without relief, with it, and the difference four times brighter; above with ray tracing off, below with it on](m9-media/rock_relief.jpg)

- Ledges, thin beds, joints and grain now tilt the normal, so light and shade follow them. This holds for cliffs, floating islands and loose rocks.
- The noise returns its own slope, so the relief needs no further samples of it.
- Each part fades once a pixel cannot resolve it. Moss, snow, stones, mud and masonry cover it. No face turns by more than about 55°.
- Only the light changes: outlines and collision stay as they were, and ledges cast no shadows of their own.
- Level ground is not affected. Its cached pages already carry their own bumps.

## Bloom

![A lantern at dusk without bloom and with it, below enlarged](m9-media/bloom.jpg)

- **Lit paper shines now.** Lanterns lit the ground while their own screens stayed dark, so there was nothing to bloom. The paper of the stone lanterns
  and the bridgehead lamps gives light of its own, in step with the flicker of its flame and with the fire intensity setting.
  Small lanterns that are part of a building shine steadily.
- **How it works:** light above the knee is taken out of its pixel, blurred through up to seven ever smaller pictures and added again, after the
  temporal filter and before exposure and tone mapping. It moves light and makes none.
- **Controls:** SAGE·Lab's Bloom Gain and Bloom Knee, which until now reached only the path tracer. At gain 0 the pass does not run.
  The gain sets the share of light that spreads: 0.22, the default, gives 41 %. The path tracer adds light instead, so the same numbers look different there.
- The ReShade effect `SAGE_Bloom` is still there. Used together with this, the picture blooms twice.

## Fixture

`m9.surface-finish` runs the game's own shaders, and bloom through the engine's own class and render graph.

| Check | Result |
| --- | --- |
| Slope of the five parts of the relief against the slope of their values, 8192 points | off by 0.09 to 0.21 % (limit 3 %) |
| Normals near by | turn by 14.6° on average |
| Normals far away, or with relief off | do not turn |
| Bloom on a picture below the knee, or at gain 0 | not a bit changes |
| All light before and after bloom, one lamp | equal within 0.02 % (limit 1 %) |
| Glow of that lamp, 640 × 360 | falls steadily to 120 pixels away, alike on all four sides within 12 % |
| One broken and one absurdly bright pixel | do not spread |
| Validation layers | 0 errors, 0 warnings |

## In the streamed world

| Check, 1280 × 720 | Result |
| --- | --- |
| The bay with and without relief | RMSE 0.0214. Two pictures with relief differ by 0.0015 |
| A lantern at dusk with and without bloom, no plants | RMSE 0.0084. Two pictures with bloom differ by 0.0005 |
| GPU time of bloom | 0.22 to 0.29 ms |
| Validation layers | 0 errors, 0 warnings |

GPU time of the surface pass (`M7GBufferMotion`, milliseconds) with the shaders as committed before and as they are now, two runs each:

| View | Before | Now |
| --- | --- | --- |
| Bay | 1.45, 1.62 | 1.44, 1.54 |
| One rock face fills the picture | 2.54, 2.64 | 2.89, 2.95 |
| Below the islands | 1.87, 1.87 | 1.90 (and 2.35 once) |
| Meadow | 0.70, 0.70 | 0.71, 0.70 |

Raw figures: [m9_finish_player_result.json](m9-media/m9_finish_player_result.json). To look: `sage2_player --world`, and `--plain-rock` or `--no-bloom` to compare.

## Whole suites

- **Debug build:** 141 tests, 140 passed at the first attempt. `bootstrap.legacy-provenance` needs the `legacy/sage` submodule, which is not checked out in this worktree.
- **ASan/UBSan and ThreadSanitizer:** 29/30 each, with the same failure. These builds have no graphics, so they do not cover the new GPU code.

## Found on the way

- Wet rock near the sea had hard white glints once it had relief. Steep rock now sheds its water and stays duller.
- The first version of the lantern check failed although bloom worked: plants swaying against the evening sky made any two pictures differ. It now runs
  without plants and averages over the flicker of the flame.

## Not done yet

- Ledges do not shade each other or show in the outline; that needs geometry or a height search.
- Lit paper does not show in ray-traced reflections. The lamp's light on the ground does.
- Sculpted props other than rocks keep their smooth normals until glTF normal maps work here.
- Windows of houses do not shine. Bloom was judged by eye on one screen, and only with the default AgX tone mapping.
