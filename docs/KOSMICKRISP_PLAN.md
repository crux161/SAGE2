# KosmicKrisp beside MoltenVK on the Mac

- **Status:** planned as gates [MAC.1 to MAC.3](ROADMAP.md#mac--vulkan-drivers-on-the-mac), 2026-12-28. SAGE2 still runs on MoltenVK 1.4.2. No run of SAGE2 on KosmicKrisp has been judged
- **Recommendation:** add KosmicKrisp first, make it the default on Apple silicon once the evidence is in, and keep MoltenVK for what KosmicKrisp does not cover

## What changed

macOS has no Vulkan of its own; a driver has to translate to Apple's Metal. SAGE2 uses MoltenVK for that.

- KosmicKrisp is a newer such driver by LunarG, part of Mesa. It passed the conformance tests for Vulkan 1.3 in October 2025 and for 1.4 in September 2026 ([Khronos](https://www.khronos.org/blog/from-portability-to-conformance-a-new-chapter-for-layered-vulkan-on-apple)).
- In the same article Khronos deprecates MoltenVK and recommends KosmicKrisp for macOS. MoltenVK keeps working and is maintained by volunteers, but gets no new Vulkan versions or extensions.
- KosmicKrisp needs Apple silicon and macOS 26 or later. There is no iOS version so far ([Mesa](https://docs.mesa3d.org/drivers/kosmickrisp.html)), and there will be none for Intel Macs.
- This already reaches us. Vulkan 1.4.370 dropped `VK_KHR_portability_subset`, which MoltenVK requires, and six of our tests failed on the warning about it ([report](evidence/M9-WATER-LOOK-2026-12-28.md)).

| Computer | Driver |
| --- | --- |
| Apple silicon, macOS 26 or later | KosmicKrisp once MAC.3 passes, also in shipped applications. MoltenVK until then |
| Apple silicon, older macOS | MoltenVK |
| Intel Mac | MoltenVK. SAGE2 has never been tested on one |
| iPhone and iPad | Not a target of SAGE2 today. MoltenVK would be the only way |

## What both drivers report here

Read with `vulkaninfo` on the M4 Pro, macOS 27, on 2026-12-28, from the Vulkan SDK 1.4.370 that is installed there. These are the drivers' own statements, not tests of SAGE2.

| | KosmicKrisp | MoltenVK 1.4.2 | For SAGE2 |
| --- | --- | --- | --- |
| Vulkan version | 1.4.370 | 1.4.357 | needs 1.3 |
| Device extensions | 145 | 130 | |
| `VK_KHR_portability_subset` | no | yes | our special case goes away |
| Sampled images per shader stage | 1,048,576 | 256 | today's limit for textures per scene on the Mac |
| Storage buffers per shader stage | 1,048,576 | 31 | |
| `drawIndirectCount` | yes | no | would let the GPU decide how many draws there are |
| `nullDescriptor` | yes | no | |
| Push constants | 256 bytes | 4096 bytes | to be checked against every pipeline |
| Subgroup size | 32 | 4 to 32 | |
| `fillModeNonSolid` | no | yes | not used by SAGE2 |
| Barycentric coordinates in fragment shaders | no | yes | not used by SAGE2 |
| Timestamp step | 41.67 ns | 1 ns | MoltenVK's times for single passes are about 0.01 ms and useless; whether KosmicKrisp's are real is to be shown |
| Ray queries, acceleration structures | no | no | ray tracing on the Mac stays in our own compute shaders |
| `VK_EXT_device_fault` | no | no | no details about a lost device from either |

Khronos also names two tools that work on KosmicKrisp and not on MoltenVK: validation on the GPU and `printf` in shaders.

## Where SAGE2 is tied to MoltenVK

| Place | Today | Change |
| --- | --- | --- |
| [`cmake/Sage2Vulkan.cmake`](../cmake/Sage2Vulkan.cmake) | one driver file, fixed when configuring; stops without it | a choice, `SAGE2_MAC_DRIVER` |
| [`tools/install_moltenvk.py`](../tools/install_moltenvk.py), [`sdk/vulkan-macos.json`](../sdk/vulkan-macos.json) | pinned MoltenVK archive with hash | both drivers pinned |
| [`renderer.cpp`](../engine/src/render/renderer.cpp), nine GPU tests | enable the portability extension if it is offered | right as it is; the test copies become one shared helper |
| [`portability.hpp`](../engine/src/render/portability.hpp) | passes over one warning | stays as long as MoltenVK does |
| [`reshade_fx.cpp`](../engine/src/render/reshade_fx.cpp) | no sampler LOD bias on any Mac | ask the driver, not the operating system |
| [`check_m9_player.py`](../tools/check_m9_player.py) | does not trust pass times | trust them where they are shown to be real |
| `sage2_graphics_abi.h` | device name, but no driver name | driver name and version |
| [SEED.md](../SEED.md), [README](../README.md), M11.6 | name MoltenVK only | both, after MAC.3 |

No second renderer is needed. Both are Vulkan 1.3 or later, and the engine asks for features and not for driver names. That rule stays: a driver's name may be shown and recorded, and only a documented fault of one version may switch anything by it.

## Where the driver comes from

The LunarG Vulkan SDK 1.4.370 is installed on the development Mac, and its owner has cleared it for SAGE2 builds on Apple systems. Nothing has to be downloaded. The same driver file is also in `/usr/local/lib`.

| | |
| --- | --- |
| Driver | `macOS/lib/libvulkan_kosmickrisp.dylib` in the SDK, arm64 only, 9.5 MB |
| Source | `github.com/LunarG/KosmicKrisp`, revision `adad2398e9916187715a8e79e698ad8d1da69eb6` |
| SHA-256 | `ea86832e87331e83d0f9b96a2cc1d65426e927906b46e437fea4ae02fb454631` |
| Terms | The SDK says that it holds only open source, mostly MIT or Apache 2.0, each part under its own licence. The driver's own notice still has to be collected before an application ships with it |

The SDK's folder is a setting (`VULKAN_SDK`), because it differs between computers.

## Steps

**MAC.1 — either driver.** Choose the driver when building and when starting the player. Pin KosmicKrisp from the installed SDK with version and hash. The GPU tests can run on each. MoltenVK stays the default.

**MAC.2 — evidence.** Collected by the [developer mode](DEV_MODE_PLAN.md), outside working sessions: `quick`, `timing` and a `soak` of one hour on each driver, then `compare`. KosmicKrisp passes when

- every GPU test passes on it, with the same limits as on MoltenVK
- there is no validation error or warning, no lost device and no freeze
- pictures agree with MoltenVK's within the limits that two runs on one driver need, or each difference is explained
- the median frame is at most 5 % slower and the 99th percentile at most 10 %
- memory does not grow during the hour
- starting with an empty shader cache takes at most 1.5 times as long

**MAC.3 — switch.** KosmicKrisp becomes the default on Apple silicon with macOS 26 or later. Applications exported by M11.6 carry KosmicKrisp and the loader with their notices, not MoltenVK, and start on a Mac without a Vulkan SDK. MoltenVK stays in the repository for comparison and for older systems. A decision record says why, and what would reverse it.

If MAC.2 fails, MoltenVK stays the default, the faults go to Mesa with a small example if the owner agrees, and MAC.2 is repeated with the next version. Nothing is lost by MAC.1.

## Open questions

- **Does KosmicKrisp hide less?** Metal can track resources by itself; the headers of the Metal 4 command interface, which KosmicKrisp is built on, do not mention it. Mistakes in barriers may therefore show there that MoltenVK hides. That would make it the better driver for development too, but it is no substitute for a graphics card of its own ([QA.3](ROADMAP.md#gate-qa3--explicit-vulkan-on-discrete-cards)).
- **One application for old and new macOS.** Carrying both drivers and choosing at start is possible in principle. It is only worth it if older macOS versions are to be supported, which has not been decided.
- **Vulkan headers.** Ours are 1.4.363 and still know the dropped extension. Newer ones do not, but the engine names it by its text, so an update should build. MAC.1 tries that.
- **LunarG's paper** "The State of Vulkan on Apple" (October 2026) describes how to choose between both drivers. Its site could not be read from here; read it before MAC.1.
