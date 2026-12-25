# raylib examples for SAGE2

[20 independent ports · 207 remaining](CATALOG.md). Each project has its own CMake entry point, `main.cpp`, interactive window and behavioral test. Open a project directory directly or build the collection. The main SAGE2 build is unchanged.

## Run one

Start at the SAGE2 repository root. Use CMake 3.25+, Ninja, Python 3.11+, a C++23 toolchain with `std::format` and `std::expected`, the Vulkan loader, `slangc` and `spirv-val`. On macOS prepare the pinned ICD with `python3 tools/install_moltenvk.py`. The projects build against the local SAGE2 source and its pinned dependencies. No Qt, .NET, raylib checkout or raylib library is needed.

```sh
cmake -S examples/raylib/shapes/shapes_double_pendulum -B build/one-port -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/one-port -j 8
ctest --test-dir build/one-port --output-on-failure
./build/one-port/shapes_double_pendulum
```

## Run the collection

```sh
cmake -S examples/raylib -B build/ports -G Ninja -DCMAKE_BUILD_TYPE=Release -DSAGE2_EXAMPLE_WINDOWS=ON
cmake --build build/ports -j 8
ctest --test-dir build/ports --output-on-failure
./build/ports/core/core_2d_camera_platformer/core_2d_camera_platformer
```

Leave `SAGE2_EXAMPLE_WINDOWS` off for display-free tests. Each executable accepts `--test` to run its state checks and submit overlay batches at two scales through the SAGE2 ABI. The collection also checks the inventory and notice. Window tests run serially with `--capture frame.ppm`, advance 72 simulated steps, present three frames and check dimensions, background coverage and foreground contrast in the Vulkan readback. Each capture stays in that project's build directory. These checks use scripted input and do not verify physical devices.

## Controls

Escape closes the window except in the confirmation example. Each name matches the executable and its upstream filename stem.

| Core | Interaction |
| --- | --- |
| [core_basic_window](core/core_basic_window/main.cpp) | Open the window and close it with Escape. |
| [core_basic_screen_manager](core/core_basic_screen_manager/main.cpp) | Wait 121 frames. Enter or tap cycles title, play and ending. |
| [core_window_should_close](core/core_window_should_close/main.cpp) | Escape or close requests confirmation. Y accepts and N cancels. |
| [core_input_keys](core/core_input_keys/main.cpp) | Hold arrow keys to move, including diagonally. |
| [core_input_mouse](core/core_input_mouse/main.cpp) | Click different buttons to change color. H toggles the pointer. |
| [core_input_mouse_wheel](core/core_input_mouse_wheel/main.cpp) | Scroll to move the box vertically. |
| [core_delta_time](core/core_delta_time/main.cpp) | Scroll to adjust the frame cap. Zero removes the host delay. R resets both circles. |
| [core_random_values](core/core_random_values/main.cpp) | Watch the inclusive −8 to 5 draw every 120 frames. |
| [core_scissor_test](core/core_scissor_test/main.cpp) | Move the 300 × 300 clip region. S toggles clipping. |
| [core_2d_camera_mouse_zoom](core/core_2d_camera_mouse_zoom/main.cpp) | Pan with left drag. 1 selects wheel zoom and 2 selects horizontal right drag. |
| [core_2d_camera_platformer](core/core_2d_camera_platformer/main.cpp) | Left/right move, Space jumps, wheel zooms, C cycles five camera policies and R resets. |

| Shapes | Interaction |
| --- | --- |
| [shapes_bouncing_ball](shapes/shapes_bouncing_ball/main.cpp) | Space pauses. G toggles gravity. |
| [shapes_collision_area](shapes/shapes_collision_area/main.cpp) | Move the blue square. Space freezes the gold rectangle. |
| [shapes_double_pendulum](shapes/shapes_double_pendulum/main.cpp) | Watch the two coupled arms and fading endpoint trail. |
| [shapes_following_eyes](shapes/shapes_following_eyes/main.cpp) | Move the pointer inside and beyond each eye. |
| [shapes_lines_bezier](shapes/shapes_lines_bezier/main.cpp) | Drag either endpoint to change the cubic curve. |
| [shapes_rectangle_scaling](shapes/shapes_rectangle_scaling/main.cpp) | Drag the lower-right handle to the minimum or window edges. |

| Text | Interaction |
| --- | --- |
| [text_format_text](text/text_format_text/main.cpp) | Compare padded scores and measured frame time. |
| [text_input_box](text/text_input_box/main.cpp) | Hover to type up to nine ASCII characters (32–125). Backspace deletes. |
| [text_writing_anim](text/text_writing_anim/main.cpp) | Hold Space to reveal text faster. Enter restarts. |

## Implementation choices

The [host](common/host.cpp) uses SDL3 for events and Vulkan surface creation. It submits SAGE2 vector primitives and TrueType text through the C11 ABI. The renderer composites overlays in its post-processing path. The background uses quarter scale and one sample while the 800 × 450 logical canvas maps to the drawable at native pixel density. The default typeface is the existing Karla file in the Recast demo tree. Set `SAGE2_EXAMPLE_FONT` to an absolute TTF path to replace it.

Frame-based examples retain their nominal 60 Hz counters. The platformer and pendulum use elapsed time. The platformer centers maps smaller than the viewport and clears velocity on reset. The pendulum caps stalls at 100 ms and redraws a bounded trail instead of keeping a render texture. Overlay ABI v1 clips shapes only, so the scissor reveals concentric rings. The resize handle is square. Labels, colors and typography are adapted for SAGE2.

## Origin and source redistribution

These are altered ports of [raylib examples at 914034f1880b](https://github.com/raysan5/raylib/tree/914034f1880b53e8c861a7dc68762e7655f2192d/examples), originally by Ramon Santamaria and the contributors credited in each source. Keep the [unaltered zlib/libpng notice](LICENSE), original credits and alteration markers with redistributed source, including when extracting a single project. The shared SAGE2 host is covered by the [repository license](../../LICENSE). No raylib media or third-party example assets are bundled. Check the separate terms of any resources added later.

The inventory covers each `examples/<category>/*.c` in the pinned snapshot. To audit the full source list, individual author credits and exact license bytes against an initialized reference checkout, run the following from the repository root. Append `--write` to refresh the checklist after adding a port.

```sh
python3 examples/raylib/catalog.py --upstream legacy/sage/resources/examples/raylib
```
