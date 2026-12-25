# raylib examples for SAGE2

[97 independent ports · 130 remaining](CATALOG.md). Each project has its own CMake entry point, `main.cpp`, interactive window and behavioral test. Open a project directory directly or build the collection. The main SAGE2 build is unchanged.

All 49 core and 45 shapes examples are available, along with three text examples. See the [inventory](CATALOG.md) for the remaining work.

## Run one

Start at the SAGE2 repository root. Use CMake 3.25+, Ninja, Python 3.11+, a C++23 toolchain with `std::format` and `std::expected`, the Vulkan loader, `slangc` and `spirv-val`. On macOS prepare the pinned ICD with `python3 tools/install_moltenvk.py`. The projects build against the local SAGE2 source and its pinned dependencies. No Qt, .NET, raylib checkout or raylib library is needed.

```sh
cmake -S examples/raylib/shapes/shapes_double_pendulum -B build/one-port -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/one-port -j 8
ctest --test-dir build/one-port --output-on-failure
./build/one-port/shapes_double_pendulum
```

## Run the collection

The full build also needs development headers and libraries for OpenSSL Crypto (digest example) and giflib 5.1+ (screen recording). On Homebrew the packages are `openssl` and `giflib`. The individual projects request only their own dependencies.

```sh
cmake -S examples/raylib -B build/ports -G Ninja -DCMAKE_BUILD_TYPE=Release -DSAGE2_EXAMPLE_WINDOWS=ON
cmake --build build/ports -j 8
ctest --test-dir build/ports --output-on-failure
./build/ports/core/core_2d_camera_platformer/core_2d_camera_platformer
```

Leave `SAGE2_EXAMPLE_WINDOWS` off for display-free tests. Each executable accepts `--test` to run its state checks and submit overlay batches at two scales through the SAGE2 ABI. The collection also checks the inventory and notice. Window tests run serially with `--capture frame.ppm`, advance 72 simulated steps, present three frames and check dimensions, background coverage and foreground contrast in the Vulkan readback. The resizable examples also request a native window resize. Each capture stays in that project's build directory. Scripted input exercises the state machines. Physical multitouch, controller vibration, monitor switching and exclusive fullscreen require separate hardware checks.

To run just one category in a configured collection build, choose its command below.

```sh
ctest --test-dir build/ports -R '^raylib[.](window[.])?core_' --output-on-failure
ctest --test-dir build/ports -R '^raylib[.](window[.])?shapes_' --output-on-failure
```

## Controls

Escape closes the window except in the confirmation example. On macOS the clipboard, recording and undo shortcuts also accept Command. Each name matches the executable and its upstream filename stem.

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
| [core_2d_camera](core/core_2d_camera/main.cpp) | Left/right walk. A/S rotate to ±40°. The wheel zooms. R resets rotation and zoom. |
| [core_2d_camera_split_screen](core/core_2d_camera_split_screen/main.cpp) | WASD and arrows independently move the red and blue players. Each half tracks its own player. |
| [core_3d_camera_mode](core/core_3d_camera_mode/main.cpp) | Inspect the perspective projection of a cube and ground grid. |
| [core_3d_camera_free](core/core_3d_camera_free/main.cpp) | WASD fly, Space/Ctrl rise and fall, mouse looks, wheel moves forward or back and Z aims at the origin. |
| [core_3d_camera_first_person](core/core_3d_camera_first_person/main.cpp) | 1–4 select free, first person, third person and orbit. P toggles orthographic projection. |
| [core_3d_camera_fps](core/core_3d_camera_fps/main.cpp) | WASD move, mouse looks, Space jumps and left Ctrl crouches. Watch acceleration, drag and head bob. |
| [core_3d_camera_split_screen](core/core_3d_camera_split_screen/main.cpp) | W/S move the first camera on Z. Up/down move the second camera on X. |
| [core_3d_picking](core/core_3d_picking/main.cpp) | Left click casts a ray or clears selection. Right click toggles free movement. |
| [core_world_screen](core/core_world_screen/main.cpp) | Move with WASD, orbit with the mouse and zoom with the wheel. The label follows a point above the cube. |
| [core_vr_simulator](core/core_vr_simulator/main.cpp) | WASD and mouse drive a simulated stereo pair with radial distortion and per-channel correction. |
| [core_automation_events](core/core_automation_events/main.cpp) | Arrows and Space play the platformer. R resets and the wheel zooms. S starts or stops recording, A replays, and dropping a .rae or .txt event list loads it. |
| [core_clipboard_text](core/core_clipboard_text/main.cpp) | Type or use Ctrl+X/C/V to cut, copy or paste. Buttons also clear or select sample text. |
| [core_compute_hash](core/core_compute_hash/main.cpp) | Type, clear with Ctrl+A and press Enter to display Base64, CRC32, MD5, SHA-1 and SHA-256. |
| [core_custom_frame_control](core/core_custom_frame_control/main.cpp) | Up/down adjust the frame limit by 20 fps. Space pauses motion. |
| [core_custom_logging](core/core_custom_logging/main.cpp) | The engine sends a startup message to a timestamped callback. Space adds a message. |
| [core_directory_files](core/core_directory_files/main.cpp) | Click folders to descend. Up or Backspace goes to the parent. Scroll the filtered .png and .c list. |
| [core_drop_files](core/core_drop_files/main.cpp) | Drop files to append their paths. Scroll the list of up to 4,096 entries. |
| [core_highdpi_demo](core/core_highdpi_demo/main.cpp) | Resize the two rulers. N moves to the next display. |
| [core_highdpi_testbed](core/core_highdpi_testbed/main.cpp) | Compare pointer, window and drawable coordinates. Space toggles desktop fullscreen and F requests exclusive fullscreen. |
| [core_input_actions](core/core_input_actions/main.cpp) | Tab alternates WASD and arrows or D-pad and face buttons. Fire with Space or the mapped controller button to recenter. Release changes color. |
| [core_input_gamepad](core/core_input_gamepad/main.cpp) | Left/right select a controller. Inspect sticks, triggers and buttons. Click Vibrate to request one second of rumble. |
| [core_input_gestures](core/core_input_gestures/main.cpp) | Tap, double tap, hold, drag, swipe or pinch in the panel. A mouse can simulate one contact. |
| [core_input_gestures_testbed](core/core_input_gestures_testbed/main.cpp) | Compare drag and pinch angles. Toggle the repeat and hold filters. |
| [core_input_multitouch](core/core_input_multitouch/main.cpp) | Track up to ten fingers. Hold the left mouse button for one contact. |
| [core_input_virtual_controls](core/core_input_virtual_controls/main.cpp) | Hold a direction on the virtual pad with a finger or mouse. |
| [core_keyboard_testbed](core/core_keyboard_testbed/main.cpp) | Press keys to see held scancodes, key names and entered characters. |
| [core_monitor_detector](core/core_monitor_detector/main.cpp) | Inspect the desktop map. Enter moves the window to the next display. |
| [core_random_sequence](core/core_random_sequence/main.cpp) | Space shuffles the bars. Up/down change the number of distinct ranks. |
| [core_render_texture](core/core_render_texture/main.cpp) | A ball bounces within a rotating 300 × 300 offscreen target. The red corner marks its origin. |
| [core_screen_recording](core/core_screen_recording/main.cpp) | Ctrl+R starts or stops a GIF of the sine-wave motion. |
| [core_smooth_pixelperfect](core/core_smooth_pixelperfect/main.cpp) | S toggles fractional camera motion and O toggles overscan on the 160 × 90 target. |
| [core_storage_values](core/core_storage_values/main.cpp) | R generates a score pair. Enter saves both slots. Space loads them. |
| [core_text_file_loading](core/core_text_file_loading/main.cpp) | Scroll the included reading sample or drop a text file smaller than 1 MB. |
| [core_undo_redo](core/core_undo_redo/main.cpp) | Move with the arrows and change color with Space. Ctrl+Z/Y traverse 26 states. A new edit replaces the redo branch. |
| [core_viewport_scaling](core/core_viewport_scaling/main.cpp) | Resize and use the two arrow pairs to cycle four resolutions and six scaling rules. |
| [core_window_flags](core/core_window_flags/main.cpp) | F/B select fullscreen modes. R/D/T/M toggle resize, decorations, topmost and maximize. H/N/U hide, minimize or unfocus for 240 ticks. A/V control background updates and frame pacing. |
| [core_window_letterbox](core/core_window_letterbox/main.cpp) | Resize around a 640 × 480 canvas. Move the pointer into the margins to see clamping. Space changes the bands. |
| [core_window_web](core/core_window_web/main.cpp) | Watch the callback advance a frame counter in the native host. |

| Shapes | Interaction |
| --- | --- |
| [shapes_ball_physics](shapes/shapes_ball_physics/main.cpp) | Drag and throw balls. Right click spawns one, Ctrl + right drag spawns continuously, middle click shakes and the wheel changes gravity. |
| [shapes_basic_shapes](shapes/shapes_basic_shapes/main.cpp) | Compare filled, gradient and outlined primitives and watch the rotating hexagon. |
| [shapes_bouncing_ball](shapes/shapes_bouncing_ball/main.cpp) | Space pauses. G toggles gravity. |
| [shapes_bullet_hell](shapes/shapes_bullet_hell/main.cpp) | Arrows or WASD adjust rows and speed. Z/X change the interval. Hold Space to change rotation, Enter toggles outlines and C clears. |
| [shapes_circle_sector_drawing](shapes/shapes_circle_sector_drawing/main.cpp) | Drag angle, radius and segment sliders to compare automatic and manual tessellation. |
| [shapes_clock_of_clocks](shapes/shapes_clock_of_clocks/main.cpp) | Space changes between 12 and 24 hours. Watch the hands form six local time digits. |
| [shapes_collision_area](shapes/shapes_collision_area/main.cpp) | Move the blue square. Space freezes the gold rectangle. |
| [shapes_colors_palette](shapes/shapes_colors_palette/main.cpp) | Hover a swatch or hold Space to reveal all names. |
| [shapes_dashed_line](shapes/shapes_dashed_line/main.cpp) | Up/Down set dash length. Left/Right set the gap. C cycles colors. |
| [shapes_digital_clock](shapes/shapes_digital_clock/main.cpp) | Space switches between seven-segment digits and analog hands. |
| [shapes_double_pendulum](shapes/shapes_double_pendulum/main.cpp) | Watch the two coupled arms and fading endpoint trail. |
| [shapes_drag_puzzle](shapes/shapes_drag_puzzle/main.cpp) | Drag each piece into the matching outline. |
| [shapes_easings_ball](shapes/shapes_easings_ball/main.cpp) | R restarts the current stage. Enter replays the completed slide, expansion and fade. |
| [shapes_easings_box](shapes/shapes_easings_box/main.cpp) | Space resets the drop, bounce, spin, stretch and fade. |
| [shapes_easings_rectangles](shapes/shapes_easings_rectangles/main.cpp) | Space replays the shrinking grid after it finishes. |
| [shapes_easings_testbed](shapes/shapes_easings_testbed/main.cpp) | Left/Right choose X motion and Up/Down choose Y. Q/W and A/S change duration. Enter plays or pauses, T toggles the time limit and Space resets. |
| [shapes_ellipse_collision](shapes/shapes_ellipse_collision/main.cpp) | A or B chooses the ellipse that follows the pointer. Check overlap and point containment. |
| [shapes_following_eyes](shapes/shapes_following_eyes/main.cpp) | Move the pointer inside and beyond each eye. |
| [shapes_hilbert_curve](shapes/shapes_hilbert_curve/main.cpp) | Set order, size and thickness. Toggle animation to trace one step per frame or show the whole curve. |
| [shapes_kaleidoscope](shapes/shapes_kaleidoscope/main.cpp) | Draw with the left button. Use < and > to step through mirrored strokes or Reset to clear. |
| [shapes_lines_bezier](shapes/shapes_lines_bezier/main.cpp) | Drag either endpoint to change the cubic curve. |
| [shapes_lines_drawing](shapes/shapes_lines_drawing/main.cpp) | Left drag paints, right drag erases, middle click clears and the wheel changes width. |
| [shapes_logo_raylib](shapes/shapes_logo_raylib/main.cpp) | Inspect the centered square and typeset wordmark. |
| [shapes_logo_raylib_anim](shapes/shapes_logo_raylib_anim/main.cpp) | Watch the border grow and letters appear. R replays after the fade. |
| [shapes_math_angle_rotation](shapes/shapes_math_angle_rotation/main.cpp) | Compare the moving radius with four fixed angles. |
| [shapes_math_sine_cosine](shapes/shapes_math_sine_cosine/main.cpp) | Pause and scrub the angle to compare projections, waves and trigonometric values. |
| [shapes_mouse_trail](shapes/shapes_mouse_trail/main.cpp) | Move the pointer to leave a shrinking trail. |
| [shapes_outlines_testbed](shapes/shapes_outlines_testbed/main.cpp) | Adjust outline and shape sliders to compare single-pixel, world and screen widths. Drag or use WASD to pan. Wheel or Up/Down zoom. C recenters and Z resets zoom. |
| [shapes_outlines_thickness](shapes/shapes_outlines_thickness/main.cpp) | Slide across zero to move the stroke inside or outside each boundary. |
| [shapes_penrose_tile](shapes/shapes_penrose_tile/main.cpp) | Up/Down change the generation and restart the turtle drawing. |
| [shapes_pie_chart](shapes/shapes_pie_chart/main.cpp) | Set the slice count, edit labels and drag values. Hover slices and toggle values, percentages or a donut hole. |
| [shapes_polygon_lines](shapes/shapes_polygon_lines/main.cpp) | Up/Down adjust the outlines of rotating polygons. |
| [shapes_rectangle_advanced](shapes/shapes_rectangle_advanced/main.cpp) | Compare independent left and right corner radii across five gradients. |
| [shapes_rectangle_scaling](shapes/shapes_rectangle_scaling/main.cpp) | Drag the lower-right handle to the minimum or window edges. |
| [shapes_recursive_tree](shapes/shapes_recursive_tree/main.cpp) | Tune angle, length, decay, depth and width. Switch between straight and curved branches. |
| [shapes_ring_drawing](shapes/shapes_ring_drawing/main.cpp) | Adjust angles, radii and segments. Toggle fill, ring outline and sector outline independently. |
| [shapes_rlgl_color_wheel](shapes/shapes_rlgl_color_wheel/main.cpp) | Drag to pick a color or adjust center value. Wheel changes triangle count, Up/Down resize, hold Space to show edges and Ctrl+C copies hex. |
| [shapes_rlgl_triangle](shapes/shapes_rlgl_triangle/main.cpp) | Drag RGB vertices. Space toggles wireframe. Left enables backface culling, Right disables it and R resets positions. |
| [shapes_rounded_rectangle_drawing](shapes/shapes_rounded_rectangle_drawing/main.cpp) | Change dimensions, roundness, thickness and segment count. Compare the fill and outline with the reference box. |
| [shapes_simple_particles](shapes/shapes_simple_particles/main.cpp) | Left/Right select water, smoke or fire. Up/Down adjust emission. Drag to move the source. |
| [shapes_splines_drawing](shapes/shapes_splines_drawing/main.cpp) | Choose linear, B-spline, Catmull–Rom or cubic Bézier with 1–4 or the tabs. Drag points and handles, right click to add a point and adjust width or guides. |
| [shapes_starfield_effect](shapes/shapes_starfield_effect/main.cpp) | Wheel controls speed. Space switches between streaks and dots. |
| [shapes_top_down_lights](shapes/shapes_top_down_lights/main.cpp) | Left drag moves the first light. Right click adds lights up to 16. F1 shows the first light's shadow volumes. |
| [shapes_triangle_strip](shapes/shapes_triangle_strip/main.cpp) | Change the segment count and toggle triangle outlines. |
| [shapes_vector_angle](shapes/shapes_vector_angle/main.cpp) | Move the pointer and right drag the reference vector. Space switches between signed vector and line angles. |

| Text | Interaction |
| --- | --- |
| [text_format_text](text/text_format_text/main.cpp) | Compare padded scores and measured frame time. |
| [text_input_box](text/text_input_box/main.cpp) | Hover to type up to nine ASCII characters (32–125). Backspace deletes. |
| [text_writing_anim](text/text_writing_anim/main.cpp) | Hold Space to reveal text faster. Enter restarts. |

## Files, recording and replay

Interactive saves use the SDL preference directory for `SAGE2/CoreExamples`. The storage sample writes `storage.data`. Automation writes `automation.rae` with a 180-frame lead-in. It supports the platformer's key transitions and integer wheel events at 60 simulation ticks per second. Replaying a file affects only the sample's simulated player.

The recorder writes a timestamped GIF from Vulkan RGBA readback every sixth tick using giflib and a fixed 256-color palette. The live test records three successive frames beside the requested capture as `frame.ppm.gif`, decodes them and checks dimensions and motion. Clipboard tests use an in-memory substitute. Interactive clipboard operations access the system clipboard.

## Implementation choices

The [host](common/host.cpp) uses SDL3 for events and Vulkan surface creation. It submits SAGE2 vector primitives and TrueType text through the C11 ABI. The renderer composites overlays in its post-processing path. The background uses quarter scale and one sample while the 800 × 450 logical canvas maps to the drawable at native pixel density. The default typeface is the existing Karla file in the Recast demo tree. Set `SAGE2_EXAMPLE_FONT` to an absolute TTF path to replace it.

Frame-based examples retain their nominal 60 Hz counters. The platformer and pendulum use elapsed time. The platformer centers maps smaller than the viewport and clears velocity on reset. The pendulum caps stalls at 100 ms and redraws a bounded trail instead of keeping a render texture. Overlay ABI v1 clips shapes only, so the scissor reveals concentric rings. The resize handle is square. Labels, colors and typography are adapted for SAGE2.

The [shape helpers](common/shapes.hpp) convert polygons to horizontal spans and provide draggable controls. The [easing functions](common/easing.hpp) operate on normalized time. The two rlgl exercises use CPU color interpolation, with a 320 × 180 triangle surface and a 248 × 248 color wheel. Top-down lights combine shadow masks at 320 × 180. The painting example retains the latest 64,000 segments and dense bullet waves switch to a raster above 30,000 shots to stay within the overlay budget. The logo examples draw the name using the host typeface. The color wheel writes to the clipboard only during interactive use.

The [camera helpers](common/camera.hpp) project and depth-test boxes on the CPU. The [raster helper](common/raster.hpp) submits horizontal color runs through the same vector ABI. The camera and stereo views use a 320 × 180 raster shared across the viewport. The rotating render target and pixel-perfect examples use CPU images for offscreen passes. The stereo example simulates lens distortion on a monitor. The web example runs the frame callback on the native SDL3 loop. There is no browser or headset backend in these projects.

The window flags example maps V to host pacing because the current public API does not expose presentation mode. The monitor map reports logical bounds and refresh rate. SDL and the OS determine which window and display operations are supported. The gamepad panel uses a generic diagram. The hash panel uses OpenSSL EVP digest functions and SDL CRC32, with conventional hexadecimal byte order.

## Origin and source redistribution

These are altered ports of [raylib examples at 914034f1880b](https://github.com/raysan5/raylib/tree/914034f1880b53e8c861a7dc68762e7655f2192d/examples), originally by Ramon Santamaria and the contributors credited in each source. Keep the [unaltered zlib/libpng notice](LICENSE), original credits and alteration markers with redistributed source, including when extracting a single project. The shared SAGE2 host is covered by the [repository license](../../LICENSE). No raylib media or third-party example assets are bundled. Check the separate terms of any resources added later.

The inventory covers each `examples/<category>/*.c` in the pinned snapshot. To audit the full source list, individual author credits and exact license bytes against an initialized reference checkout, run the following from the repository root. Append `--write` to refresh the checklist after adding a port.

```sh
python3 examples/raylib/catalog.py --upstream legacy/sage/resources/examples/raylib
```
