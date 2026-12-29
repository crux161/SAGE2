# QA.3, first two lines: reused memory waits, and every GPU test looks for missing barriers

- **Date:** 2026-12-28. **Host:** Apple M4 Pro, macOS, MoltenVK 1.4.2, validation layers of Vulkan SDK 1.4.370, Debug build
- **Covers:** the first two lines of [QA.3](../ROADMAP.md#gate-qa3--explicit-vulkan-on-discrete-cards). The gate is not passed: six more lines on the Mac are open, and all of it on graphics cards of their own
- **Code:** [`render_graph.cpp`](../../engine/src/render/render_graph.cpp), [`tests/vk_validation.hpp`](../../tests/vk_validation.hpp)

## Reused memory

Short-lived resources in the render graph take turns with the same memory. A new one starts with undefined contents, and the graph took that to mean there was nothing to wait for. The previous owner could still be writing or reading.

The graph now remembers how each piece of memory was last used in the frame, and the next owner waits for that use. The old contents are still thrown away.

| Hand-over in `m5.vulkan-graph-live` | Before | Now |
| --- | --- | --- |
| Image written, then its memory taken for another image | write-after-write hazard | clean |
| Buffer written, then taken | write-after-write hazard | clean |
| Buffer read, then taken and written | write-after-read hazard | clean |

- `m5.render-graph` also checks the order without a GPU: three buffers share one piece of memory, and were created in the opposite order of their use. It failed before the change too.
- **No picture was wrong because of this, as far as we know.** One view of the world was looked at: its frame has 33 passes and reuses no memory. The next pass that does would have run into it.

## Validation in every GPU test

[The roadmap](../ROADMAP.md#key-point-of-interest-what-a-mac-cannot-show) said that nine tests ran without synchronization validation, and that forcing it on in all nine had reported nothing. **The second half was wrong:** three of the nine loaded no validation layer at all, so there was nothing to force on. Four more tests that use the engine had it switched off.

| Tests | Before | Now |
| --- | --- | --- |
| `m5.vulkan-graph-live`, `m9.surface-finish`, `m9.clouds`, `m9.ocean`, `m9.near-water`, `m9.near-spray`, `m9.cloth` | core validation only | core and synchronization, with proof |
| `m9.wind-parity`, `m9.air-grid`, `m9.fog-volume` | none | the same |
| `m3.picking-gizmo`, `m8.picking-gizmo-64`, `dcc.scene-import` | off | on, and any message fails the test |
| `m3.player-play-speed` | off, though it checked for messages | on |
| `raylib.window.*`, an optional set that is not built by default | off | on, and any message fails the test |
| The other GPU tests | on, through the engine | unchanged |

- **Proof:** each of the nine programs with a device of their own first records two writes to one buffer, once with a barrier and once without. The first must be silent and the second must be reported, or the test fails. Nothing of it is sent to the GPU.
- A missing validation layer now fails these nine programs. Before, they went on without it.
- The tests that were newly covered reported nothing.

## Whole suites

| Build | Passed | Failed |
| --- | --- | --- |
| Debug, 36 GPU tests | 36 | none; no validation message in the whole log |
| Debug, the other tests | 167 of 168 | `bootstrap.legacy-provenance` |
| ASan and UBSan | 33 of 34 | the same |
| ThreadSanitizer | 33 of 34 | the same |
| raylib examples, Release | 195 of 195, 97 of them windows | none |

- The failing test needs the `legacy/sage` submodule, which this checkout does not have.
- ThreadSanitizer ran in two parts. The full suite ran just before this change; afterwards the 13 tests whose programs the change touches were built again and passed. The sanitizer builds have no graphics and cover the order of hand-overs, not the barriers.

## Found on the way, not changed

- **A fresh build folder on this Mac picks the wrong Vulkan loader.** Since the SDK was updated, CMake finds `/usr/local/lib/vulkan.framework`, which SDL cannot load. Folders that exist already keep the right one. Until that is fixed, pass `-DSAGE2_VULKAN_LIBRARY=/opt/homebrew/lib/libvulkan.1.dylib`.
- The raylib examples ask for a font that is not in the repository. They were built with `-DSAGE2_EXAMPLE_FONT` set to the Inter font in `vendor/Inter`.

## Limits

- Tests that use the engine rely on its own switch, and `m03.capabilities-c11` checks that it is set. The planted barrier is only in the nine programs with their own device.
- Synchronization validation judges what a test records. Barriers in paths that no test runs remain unseen; listing those written by hand is the next line of QA.3.
- What shaders pick by index out of large tables is not covered. That needs validation on the GPU itself, which is a line of its own.
- All of this ran on one Mac. Whether a card from NVIDIA or AMD agrees is still open.
