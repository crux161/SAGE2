# SAGE2 ReShade FX verification evidence (macOS arm64)

- **Date:** 2026-12-23
- **Host:** Apple M4 Pro, macOS 27.0, MoltenVK, Vulkan 1.3.357, Debug build, validation on
- **Source:** `vendor/reshade` at `5810f2f2d7d5` (v6.9.1 plus 2 commits), unmodified; only its effect compiler is built
- **Guide:** [RESHADE_FX.md](../RESHADE_FX.md)

`.fx` files compile inside the engine and run as render-graph passes, after tonemapping and before the HUD.

| Test | Covers |
| --- | --- |
| `fx.abi` | C11 API, argument checks, builds without the compiler |
| `fx.compiler` | bundled effects, broken, oversized and recursive files, include paths that try to escape |
| `fx.shader-valid` | generated SPIR-V |
| `fx.player` | every effect on the path tracer, visibility buffer, hybrid and streamed world; presets, hot reload, resize, restore |
| `m8.editor-world` | Post Effects panel: add, toggle, edit, reset, missing file, unload |

All pass, with 0 validation errors and warnings ([figures](reshade-media/fx_result.json)).

| All six effects, 22 passes | GPU ms |
| --- | --- |
| Path tracer / lit | 1.94 / 0.59 |
| Visibility buffer | 1.14 |
| Hybrid lighting | 1.34 |
| World: forest / mountain / coast (960×540) | 0.80 / 0.88 / 0.90 |

GPU times are single readings and vary between runs. Each effect compiles in 0.65 to 1.4 ms.

**Not covered:** no third-party effects were tried. ReShade add-ons and HDR output are unsupported. Nothing has
run on Windows, Linux or a native Vulkan driver. The skip path for frames over the pass limit has no test.
Effects with exponential macros or endless loops are not bounded and can stall the GPU.

Captures: forest ([off](reshade-media/world_forest_off.jpg), [on](reshade-media/world_forest_all.jpg)),
coast ([off](reshade-media/world_coast_off.jpg), [on](reshade-media/world_coast_all.jpg)),
[courtyard off and on](reshade-media/hybrid_off_vs_all.jpg),
[editor](reshade-media/editor_window_effects.png), [panel](reshade-media/editor_effects_panel.png).
