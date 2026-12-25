# raylib example inventory

97 ported · 130 pending · 227 total

[Pinned upstream examples](https://github.com/raysan5/raylib/tree/914034f1880b53e8c861a7dc68762e7655f2192d/examples) · [Build and controls](README.md)

Checked entries link to independent SAGE2 projects. Unchecked entries record upstream source paths only. Review media and auxiliary code separately before porting. In particular, the car credited in `shaders_basic_pbr.c` has a noncommercial restriction.

## audio (0/11)

- [ ] `audio/audio_amp_envelope.c`
- [ ] `audio/audio_mixed_processor.c`
- [ ] `audio/audio_module_playing.c`
- [ ] `audio/audio_music_stream.c`
- [ ] `audio/audio_raw_stream.c`
- [ ] `audio/audio_sound_loading.c`
- [ ] `audio/audio_sound_multi.c`
- [ ] `audio/audio_sound_positioning.c`
- [ ] `audio/audio_spectrum_visualizer.c`
- [ ] `audio/audio_stream_callback.c`
- [ ] `audio/audio_stream_effects.c`

## core (49/49)

- [x] [`core/core_2d_camera.c`](core/core_2d_camera/main.cpp)
- [x] [`core/core_2d_camera_mouse_zoom.c`](core/core_2d_camera_mouse_zoom/main.cpp)
- [x] [`core/core_2d_camera_platformer.c`](core/core_2d_camera_platformer/main.cpp)
- [x] [`core/core_2d_camera_split_screen.c`](core/core_2d_camera_split_screen/main.cpp)
- [x] [`core/core_3d_camera_first_person.c`](core/core_3d_camera_first_person/main.cpp)
- [x] [`core/core_3d_camera_fps.c`](core/core_3d_camera_fps/main.cpp)
- [x] [`core/core_3d_camera_free.c`](core/core_3d_camera_free/main.cpp)
- [x] [`core/core_3d_camera_mode.c`](core/core_3d_camera_mode/main.cpp)
- [x] [`core/core_3d_camera_split_screen.c`](core/core_3d_camera_split_screen/main.cpp)
- [x] [`core/core_3d_picking.c`](core/core_3d_picking/main.cpp)
- [x] [`core/core_automation_events.c`](core/core_automation_events/main.cpp)
- [x] [`core/core_basic_screen_manager.c`](core/core_basic_screen_manager/main.cpp)
- [x] [`core/core_basic_window.c`](core/core_basic_window/main.cpp)
- [x] [`core/core_clipboard_text.c`](core/core_clipboard_text/main.cpp)
- [x] [`core/core_compute_hash.c`](core/core_compute_hash/main.cpp)
- [x] [`core/core_custom_frame_control.c`](core/core_custom_frame_control/main.cpp)
- [x] [`core/core_custom_logging.c`](core/core_custom_logging/main.cpp)
- [x] [`core/core_delta_time.c`](core/core_delta_time/main.cpp)
- [x] [`core/core_directory_files.c`](core/core_directory_files/main.cpp)
- [x] [`core/core_drop_files.c`](core/core_drop_files/main.cpp)
- [x] [`core/core_highdpi_demo.c`](core/core_highdpi_demo/main.cpp)
- [x] [`core/core_highdpi_testbed.c`](core/core_highdpi_testbed/main.cpp)
- [x] [`core/core_input_actions.c`](core/core_input_actions/main.cpp)
- [x] [`core/core_input_gamepad.c`](core/core_input_gamepad/main.cpp)
- [x] [`core/core_input_gestures.c`](core/core_input_gestures/main.cpp)
- [x] [`core/core_input_gestures_testbed.c`](core/core_input_gestures_testbed/main.cpp)
- [x] [`core/core_input_keys.c`](core/core_input_keys/main.cpp)
- [x] [`core/core_input_mouse.c`](core/core_input_mouse/main.cpp)
- [x] [`core/core_input_mouse_wheel.c`](core/core_input_mouse_wheel/main.cpp)
- [x] [`core/core_input_multitouch.c`](core/core_input_multitouch/main.cpp)
- [x] [`core/core_input_virtual_controls.c`](core/core_input_virtual_controls/main.cpp)
- [x] [`core/core_keyboard_testbed.c`](core/core_keyboard_testbed/main.cpp)
- [x] [`core/core_monitor_detector.c`](core/core_monitor_detector/main.cpp)
- [x] [`core/core_random_sequence.c`](core/core_random_sequence/main.cpp)
- [x] [`core/core_random_values.c`](core/core_random_values/main.cpp)
- [x] [`core/core_render_texture.c`](core/core_render_texture/main.cpp)
- [x] [`core/core_scissor_test.c`](core/core_scissor_test/main.cpp)
- [x] [`core/core_screen_recording.c`](core/core_screen_recording/main.cpp)
- [x] [`core/core_smooth_pixelperfect.c`](core/core_smooth_pixelperfect/main.cpp)
- [x] [`core/core_storage_values.c`](core/core_storage_values/main.cpp)
- [x] [`core/core_text_file_loading.c`](core/core_text_file_loading/main.cpp)
- [x] [`core/core_undo_redo.c`](core/core_undo_redo/main.cpp)
- [x] [`core/core_viewport_scaling.c`](core/core_viewport_scaling/main.cpp)
- [x] [`core/core_vr_simulator.c`](core/core_vr_simulator/main.cpp)
- [x] [`core/core_window_flags.c`](core/core_window_flags/main.cpp)
- [x] [`core/core_window_letterbox.c`](core/core_window_letterbox/main.cpp)
- [x] [`core/core_window_should_close.c`](core/core_window_should_close/main.cpp)
- [x] [`core/core_window_web.c`](core/core_window_web/main.cpp)
- [x] [`core/core_world_screen.c`](core/core_world_screen/main.cpp)

## models (0/32)

- [ ] `models/models_animation_blend_custom.c`
- [ ] `models/models_animation_blending.c`
- [ ] `models/models_animation_gpu_skinning.c`
- [ ] `models/models_animation_timing.c`
- [ ] `models/models_basic_voxel.c`
- [ ] `models/models_billboard_rendering.c`
- [ ] `models/models_bone_socket.c`
- [ ] `models/models_box_collisions.c`
- [ ] `models/models_cubicmap_rendering.c`
- [ ] `models/models_decals.c`
- [ ] `models/models_directional_billboard.c`
- [ ] `models/models_first_person_maze.c`
- [ ] `models/models_geometric_shapes.c`
- [ ] `models/models_heightmap_rendering.c`
- [ ] `models/models_loading.c`
- [ ] `models/models_loading_gltf.c`
- [ ] `models/models_loading_iqm.c`
- [ ] `models/models_loading_m3d.c`
- [ ] `models/models_loading_vox.c`
- [ ] `models/models_mesh_generation.c`
- [ ] `models/models_mesh_picking.c`
- [ ] `models/models_mesh_uv_painting.c`
- [ ] `models/models_orthographic_projection.c`
- [ ] `models/models_point_rendering.c`
- [ ] `models/models_procedural_decals.c`
- [ ] `models/models_rlgl_solar_system.c`
- [ ] `models/models_rotating_cube.c`
- [ ] `models/models_skybox_rendering.c`
- [ ] `models/models_tesseract_view.c`
- [ ] `models/models_textured_cube.c`
- [ ] `models/models_waving_cubes.c`
- [ ] `models/models_yaw_pitch_roll.c`

## others (0/4)

- [ ] `others/embedded_files_loading.c`
- [ ] `others/gl_scissor_shapes.c`
- [ ] `others/raylib_opengl_interop.c`
- [ ] `others/rlgl_standalone.c`

## shaders (0/36)

- [ ] `shaders/shaders_ascii_rendering.c`
- [ ] `shaders/shaders_basic_lighting.c`
- [ ] `shaders/shaders_basic_pbr.c`
- [ ] `shaders/shaders_cel_shading.c`
- [ ] `shaders/shaders_color_correction.c`
- [ ] `shaders/shaders_custom_uniform.c`
- [ ] `shaders/shaders_deferred_rendering.c`
- [ ] `shaders/shaders_depth_rendering.c`
- [ ] `shaders/shaders_depth_writing.c`
- [ ] `shaders/shaders_eratosthenes_sieve.c`
- [ ] `shaders/shaders_fog_rendering.c`
- [ ] `shaders/shaders_game_of_life.c`
- [ ] `shaders/shaders_hot_reloading.c`
- [ ] `shaders/shaders_hybrid_rendering.c`
- [ ] `shaders/shaders_julia_set.c`
- [ ] `shaders/shaders_lightmap_rendering.c`
- [ ] `shaders/shaders_lights_bloom.c`
- [ ] `shaders/shaders_mandelbrot_set.c`
- [ ] `shaders/shaders_mesh_instancing.c`
- [ ] `shaders/shaders_model_shader.c`
- [ ] `shaders/shaders_multi_sample2d.c`
- [ ] `shaders/shaders_normalmap_rendering.c`
- [ ] `shaders/shaders_palette_switch.c`
- [ ] `shaders/shaders_postprocessing.c`
- [ ] `shaders/shaders_raymarching_rendering.c`
- [ ] `shaders/shaders_rlgl_compute.c`
- [ ] `shaders/shaders_rounded_rectangle.c`
- [ ] `shaders/shaders_shadowmap_rendering.c`
- [ ] `shaders/shaders_shapes_textures.c`
- [ ] `shaders/shaders_simple_mask.c`
- [ ] `shaders/shaders_spotlight_rendering.c`
- [ ] `shaders/shaders_texture_outline.c`
- [ ] `shaders/shaders_texture_rendering.c`
- [ ] `shaders/shaders_texture_tiling.c`
- [ ] `shaders/shaders_texture_waves.c`
- [ ] `shaders/shaders_vertex_displacement.c`

## shapes (45/45)

- [x] [`shapes/shapes_ball_physics.c`](shapes/shapes_ball_physics/main.cpp)
- [x] [`shapes/shapes_basic_shapes.c`](shapes/shapes_basic_shapes/main.cpp)
- [x] [`shapes/shapes_bouncing_ball.c`](shapes/shapes_bouncing_ball/main.cpp)
- [x] [`shapes/shapes_bullet_hell.c`](shapes/shapes_bullet_hell/main.cpp)
- [x] [`shapes/shapes_circle_sector_drawing.c`](shapes/shapes_circle_sector_drawing/main.cpp)
- [x] [`shapes/shapes_clock_of_clocks.c`](shapes/shapes_clock_of_clocks/main.cpp)
- [x] [`shapes/shapes_collision_area.c`](shapes/shapes_collision_area/main.cpp)
- [x] [`shapes/shapes_colors_palette.c`](shapes/shapes_colors_palette/main.cpp)
- [x] [`shapes/shapes_dashed_line.c`](shapes/shapes_dashed_line/main.cpp)
- [x] [`shapes/shapes_digital_clock.c`](shapes/shapes_digital_clock/main.cpp)
- [x] [`shapes/shapes_double_pendulum.c`](shapes/shapes_double_pendulum/main.cpp)
- [x] [`shapes/shapes_drag_puzzle.c`](shapes/shapes_drag_puzzle/main.cpp)
- [x] [`shapes/shapes_easings_ball.c`](shapes/shapes_easings_ball/main.cpp)
- [x] [`shapes/shapes_easings_box.c`](shapes/shapes_easings_box/main.cpp)
- [x] [`shapes/shapes_easings_rectangles.c`](shapes/shapes_easings_rectangles/main.cpp)
- [x] [`shapes/shapes_easings_testbed.c`](shapes/shapes_easings_testbed/main.cpp)
- [x] [`shapes/shapes_ellipse_collision.c`](shapes/shapes_ellipse_collision/main.cpp)
- [x] [`shapes/shapes_following_eyes.c`](shapes/shapes_following_eyes/main.cpp)
- [x] [`shapes/shapes_hilbert_curve.c`](shapes/shapes_hilbert_curve/main.cpp)
- [x] [`shapes/shapes_kaleidoscope.c`](shapes/shapes_kaleidoscope/main.cpp)
- [x] [`shapes/shapes_lines_bezier.c`](shapes/shapes_lines_bezier/main.cpp)
- [x] [`shapes/shapes_lines_drawing.c`](shapes/shapes_lines_drawing/main.cpp)
- [x] [`shapes/shapes_logo_raylib.c`](shapes/shapes_logo_raylib/main.cpp)
- [x] [`shapes/shapes_logo_raylib_anim.c`](shapes/shapes_logo_raylib_anim/main.cpp)
- [x] [`shapes/shapes_math_angle_rotation.c`](shapes/shapes_math_angle_rotation/main.cpp)
- [x] [`shapes/shapes_math_sine_cosine.c`](shapes/shapes_math_sine_cosine/main.cpp)
- [x] [`shapes/shapes_mouse_trail.c`](shapes/shapes_mouse_trail/main.cpp)
- [x] [`shapes/shapes_outlines_testbed.c`](shapes/shapes_outlines_testbed/main.cpp)
- [x] [`shapes/shapes_outlines_thickness.c`](shapes/shapes_outlines_thickness/main.cpp)
- [x] [`shapes/shapes_penrose_tile.c`](shapes/shapes_penrose_tile/main.cpp)
- [x] [`shapes/shapes_pie_chart.c`](shapes/shapes_pie_chart/main.cpp)
- [x] [`shapes/shapes_polygon_lines.c`](shapes/shapes_polygon_lines/main.cpp)
- [x] [`shapes/shapes_rectangle_advanced.c`](shapes/shapes_rectangle_advanced/main.cpp)
- [x] [`shapes/shapes_rectangle_scaling.c`](shapes/shapes_rectangle_scaling/main.cpp)
- [x] [`shapes/shapes_recursive_tree.c`](shapes/shapes_recursive_tree/main.cpp)
- [x] [`shapes/shapes_ring_drawing.c`](shapes/shapes_ring_drawing/main.cpp)
- [x] [`shapes/shapes_rlgl_color_wheel.c`](shapes/shapes_rlgl_color_wheel/main.cpp)
- [x] [`shapes/shapes_rlgl_triangle.c`](shapes/shapes_rlgl_triangle/main.cpp)
- [x] [`shapes/shapes_rounded_rectangle_drawing.c`](shapes/shapes_rounded_rectangle_drawing/main.cpp)
- [x] [`shapes/shapes_simple_particles.c`](shapes/shapes_simple_particles/main.cpp)
- [x] [`shapes/shapes_splines_drawing.c`](shapes/shapes_splines_drawing/main.cpp)
- [x] [`shapes/shapes_starfield_effect.c`](shapes/shapes_starfield_effect/main.cpp)
- [x] [`shapes/shapes_top_down_lights.c`](shapes/shapes_top_down_lights/main.cpp)
- [x] [`shapes/shapes_triangle_strip.c`](shapes/shapes_triangle_strip/main.cpp)
- [x] [`shapes/shapes_vector_angle.c`](shapes/shapes_vector_angle/main.cpp)

## text (3/17)

- [ ] `text/text_3d_drawing.c`
- [ ] `text/text_animations.c`
- [ ] `text/text_codepoints_loading.c`
- [ ] `text/text_font_filters.c`
- [ ] `text/text_font_loading.c`
- [ ] `text/text_font_sdf.c`
- [ ] `text/text_font_spritefont.c`
- [x] [`text/text_format_text.c`](text/text_format_text/main.cpp)
- [ ] `text/text_inline_styling.c`
- [x] [`text/text_input_box.c`](text/text_input_box/main.cpp)
- [ ] `text/text_rectangle_bounds.c`
- [ ] `text/text_sprite_fonts.c`
- [ ] `text/text_strings_management.c`
- [ ] `text/text_unicode_emojis.c`
- [ ] `text/text_unicode_ranges.c`
- [ ] `text/text_words_alignment.c`
- [x] [`text/text_writing_anim.c`](text/text_writing_anim/main.cpp)

## textures (0/33)

- [ ] `textures/textures_background_scrolling.c`
- [ ] `textures/textures_blend_modes.c`
- [ ] `textures/textures_bunnymark.c`
- [ ] `textures/textures_cellular_automata.c`
- [ ] `textures/textures_clipboard_image.c`
- [ ] `textures/textures_fog_of_war.c`
- [ ] `textures/textures_framebuffer_rendering.c`
- [ ] `textures/textures_gif_player.c`
- [ ] `textures/textures_image_channel.c`
- [ ] `textures/textures_image_drawing.c`
- [ ] `textures/textures_image_generation.c`
- [ ] `textures/textures_image_kernel.c`
- [ ] `textures/textures_image_loading.c`
- [ ] `textures/textures_image_processing.c`
- [ ] `textures/textures_image_rotate.c`
- [ ] `textures/textures_image_text.c`
- [ ] `textures/textures_logo_raylib.c`
- [ ] `textures/textures_magnifying_glass.c`
- [ ] `textures/textures_mouse_painting.c`
- [ ] `textures/textures_npatch_drawing.c`
- [ ] `textures/textures_particles_blending.c`
- [ ] `textures/textures_polygon_drawing.c`
- [ ] `textures/textures_portal_window.c`
- [ ] `textures/textures_raw_data.c`
- [ ] `textures/textures_screen_buffer.c`
- [ ] `textures/textures_sprite_animation.c`
- [ ] `textures/textures_sprite_button.c`
- [ ] `textures/textures_sprite_explosion.c`
- [ ] `textures/textures_sprite_stacking.c`
- [ ] `textures/textures_srcrec_dstrec.c`
- [ ] `textures/textures_textured_curve.c`
- [ ] `textures/textures_tiled_drawing.c`
- [ ] `textures/textures_to_image.c`
