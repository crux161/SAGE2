# ReShade FX effects

SAGE2 compiles ReShade `.fx` files itself and runs them as passes of its render graph. No
injector or ReShade installation is involved, and it works wherever the engine's Vulkan
renderer does.

Effects run after tonemapping and grading, on the display-referred image, and before the gizmo
and HUD. Captures include them. With nothing enabled the frame is recorded as before: no extra
image or pass.

## Use

```sh
sage2_player --fx SAGE_Bloom,SAGE_Grade            # look-dev scene
sage2_player --world --fx path/to/Effect.fx        # streamed world
sage2_player --world --fx SAGE_Bloom,look.ini      # then apply a ReShade preset
sage2_player --fx-self-test --capture-dir DIR
```

A name that is not a file is looked up in `shaders/fx`. Programs use `Sage2FxApi`
(`include/sage2/sage2_fx_abi.h`, mirrored in `FxAbi.cs`).

| Bundled effect | Purpose |
| --- | --- |
| `SAGE_Sharpen` | contrast-adaptive sharpening that fades with distance |
| `SAGE_Clarity` | local contrast that stops at depth edges |
| `SAGE_Bloom` | five-level bloom with warm halation; the streamed world blooms by itself, so set its Bloom Gain to 0 there |
| `SAGE_DepthOfField` | round aperture, autofocus |
| `SAGE_Grade` | white balance, lift/gamma/gain, contrast, split toning, vibrance |
| `SAGE_FilmGrain` | grain and vignette |

## Supported

- Pixel, vertex and compute passes, up to 8 render targets, blending, stencil, all topologies,
  storage textures and generated mipmaps
- `COLOR` and `DEPTH`, `SRGBTexture`, `SRGBWriteEnable`, textures shared by name between effects
- `source = "file"` for R8, RG8 and RGBA8 2D textures, in the formats stb_image reads. The file
  must be in the effect's directory, a search path, or a `Textures` folder in either
- Uniform sources `frametime`, `framecount`, `timer`, `date`, `random`, `pingpong`, `mousepoint`,
  `mousedelta`, `mousebutton`, `mousewheel`, `overlay_open`, `bufready_depth`. The host supplies
  mouse state through `pointer_set`
- Hot reload, including when an included file changes. A failed edit keeps the last good version
- Presets: `Techniques`, `TechniqueSorting`, `PreprocessorDefinitions` and one section per effect

`DEPTH` is reversed, not flipped and not logarithmic. The matching `RESHADE_DEPTH_*` macros are
predefined, so the usual linearisation returns view distance / 1000 m (`depth_far_plane`). It has
the render resolution, which may differ from the back buffer.

## Bit depth

The back buffer has 10 bits per channel (`BUFFER_COLOR_BIT_DEPTH` 10, `BUFFER_COLOR_FORMAT` 24) when the
GPU can blend to one, and is dithered once, after the last effect, so grading does not put contours in the
sky. As in ReShade, `SRGBTexture` and `SRGBWriteEnable` do nothing on such a buffer. An enabled effect that
still asks for them there, or does not compile, takes the whole chain back to an 8-bit buffer with sRGB
views; the effects are then recompiled with `BUFFER_COLOR_BIT_DEPTH` 8. `SAGE_Linear.fxh` shows how to
support both.

## Not supported

- The M0.3 raster preview, which does not use the render graph
- ReShade add-ons, `key` and other keyboard sources, and effects that need another game's buffers
- HDR output: the back buffer holds display-referred sRGB values

Community effects that include `ReShade.fxh` find our version of it. Effects relying on other
shared headers need those in a search path.

## Limits

`.fx` files are untrusted input. Includes and textures must resolve, after links, inside the
effect's directory or a search path. Limits: 2 MiB per file, 16 MiB and 128 files per effect,
8192 texels per axis, 512 MiB and 64 textures, 64 passes, 16 KiB of uniforms, 2^20 dispatch groups
or vertices per pass, and 200 graph passes per frame. Anything refused is explained in the log.

Two things are not bounded: preprocessor macros that expand exponentially, and shaders that
loop for too long, which can stall or lose the GPU. Only load effects you trust that far.

## Build and licence

`vendor/reshade` is a pinned, unmodified submodule under BSD-3-Clause. Only its effect compiler is
built. The build also needs `spirv.hpp` and `GLSL.std.450.h` (Khronos SPIRV-Headers), from the
submodule's `deps/spirv`, the Vulkan SDK, or `SAGE2_SPIRV_HEADERS`. If either is missing, or with
`-DSAGE2_ENABLE_RESHADE_FX=OFF`, CMake says so and every `Sage2FxApi` call returns
`SAGE2_GRAPHICS_UNSUPPORTED`.

Everything in `shaders/fx` is original work under Apache-2.0. `ReShade.fxh` and `ReShadeUI.fxh`
there are clean-room versions with the same names, not copies. Effects from elsewhere keep their
own licences; check them before shipping.
