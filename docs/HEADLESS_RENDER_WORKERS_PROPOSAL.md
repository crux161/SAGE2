# Headless multicore rendering with VROOOM

**[Roadmap CPU.0–CPU.3](ROADMAP.md#cpu-render-workers) · Linux CPU workers · no new graphics API**

Use a pool of machines without discrete GPUs to render SAGE2 scenes. Give an artist a way to queue studio plates, asset turntables and replay shots from SAGE·Lab, close the editor and return to completed images. The same queue should serve the CLI. The first useful result is a gallery of the same Mori tree from eight cameras on a server with no display.

Keep the existing Vulkan renderer and shaders. Select [VROOOM](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/README.md) as the worker's software Vulkan driver. The driver schedules CPU work within a frame. A small coordinator distributes independent frames or complete temporal sequences between worker processes. The NOISE COMPLAINT referee is a simulation process and never needs to render a frame.

## What can work without an engine change

The [graphics table](../include/sage2/sage2_graphics_abi.h) accepts a loader function and required instance extensions. It exposes a borrowed instance, accepts a host-owned surface and reads the last requested capture as tightly packed RGBA8. [Renderer initialization and swapchain creation](../engine/src/render/renderer.cpp) currently require a device with presentation support. Calling draw with zero dimensions suspends rendering.

At VROOOM revision `2ef10a0`, the [instance extension list](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/crates/vrooom-icd/src/lib.rs) includes `VK_EXT_headless_surface`. The [presentation implementation](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/crates/vrooom-icd/src/entry/wsi_rt.rs) creates a headless swapchain, advertises transfer-source usage and lists BGRA8 and RGBA8 formats. Its [device properties](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/crates/vrooom-icd/src/entry/phys_dev.rs) advertise 128 per-stage sampled images against SAGE2's minimum of 16. This is a plausible fit from source inspection. Running SAGE2's shader set and verifying the pixels remain open tests.

1. Start a dedicated worker with an approved ICD manifest in `VK_DRIVER_FILES` and an explicit `VROOOM_THREADS` budget. Load Vulkan in that process. Leave SAGE·Lab and other jobs' driver settings untouched. Reject a different selected device. Save the manifest hash, driver revision, CPU model, ISA, loader and selected device details.
2. Request `VK_KHR_surface` and `VK_EXT_headless_surface` at creation. Check Vulkan 1.3, dynamic rendering, synchronization2, shader draw parameters, descriptor arrays, partial binding, dynamic and nonuniform sampled-image indexing and `VK_KHR_swapchain`. Verify presentation queue, actual formats, usages and limits. Test the exact Slang-generated compute and graphics pipelines used by the requested mode.
3. Create the headless surface on the borrowed instance. Attach it, load a trusted cooked scene, set the camera, draw at a nonzero size, request capture and read the frame. Check dimensions, skipped flag, frame identity and exactly `4 × width × height` bytes. Detach and destroy the surface before destroying the graphics instance. Respect [engine thread ownership](../include/sage2/sage2_abi.h).
4. Start with raster preview, then hybrid lighting without hardware RT. Test reference path tracing separately. Publish supported modes per worker. Decline unsupported jobs with the missing capability. If only presentation blocks a working renderer, propose a separate versioned offscreen image target with transfer readback. A shader or descriptor failure still needs a driver fix or a qualified alternative ICD.

## From a request to a finished image

| Component | Contract |
| --- | --- |
| Submitter | Freeze scene and dependency hashes, engine build, shader bundle, target render profile, camera track, dimensions, output color space, frame range, seed, sample count and simulation steps. Send immutable content references and a versioned job description. Never take arbitrary shell commands as render jobs. |
| Coordinator | Start with a single durable file spool and one coordinator. Validate resource limits and worker capabilities. Deduplicate identical jobs. Grant a time-limited lease with an attempt ID. Heartbeat, cancel or requeue stalled work. Limit retries to two and quarantine repeat failures with their logs. |
| Worker | Fetch missing assets by digest, verify size and digest, then pin the working set. One engine owner thread per process. Reuse scene and compiled pipelines across related frames. Reset history, accumulation and exposure between independent cameras. Never run arbitrary project scripts on a shared worker. Use baked poses or validated replay samples. |
| Publisher | Write attempt-scoped temporary images, checksums and timing data. The coordinator accepts only the current lease, checks completeness and publishes a manifest atomically. Late completions cannot overwrite accepted results. Resume missing frames after restart. |
| Lab and CLI | Show queued, rendering, completed, failed and cancelled tasks with per-frame diagnostics. Offer retry, cancel and download. Frame sequences remain usable without Oski. Later LAB.11 can encode a completed sequence independently. |

**Partition by history.** Distribute independent views freely. For TAA, motion vectors, temporal denoising and adapting exposure, assign the entire ordered shot to one worker until exact state restoration is demonstrated. Restart a failed shot from its initial state. Test chunked replay with preroll against uninterrupted frames before permitting it. Let the driver tile each image. Splitting the same camera image among servers introduces seams in screen-space effects and requires a separate design.

**Color and storage.** Begin with a tagged SDR PNG after verifying the capture's transfer function and channel order against a color chart. Keep raw RGBA8 and metadata for diagnosis. At 1920 × 1080 one raw capture occupies 8,294,400 bytes. Bound in-flight readbacks and encoder queues. A linear HDR/EXR deliverable needs a pre-tonemap floating-point readback contract. Converting the current 8-bit capture cannot supply that data.

**CPU budget.** The [scheduler](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/crates/vrooom-sched/src/lib.rs) accepts a worker count, and the [driver design](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/docs/DESIGN.md) describes its command processor and compute workers. Avoid giving every process the whole machine. On a 16-core allocation compare one process with 12 driver threads, two with six each and four with three each. Include engine jobs, compiler, control and encoding time in the measurements. Bound each process by its CPU allocation and measured peak RSS. Select concurrency by completed frames per core-hour under the memory limit. Record cold start separately from warm throughput.

## Acceptance sequence

| Gate | Required evidence |
| --- | --- |
| CPU.0 · compatibility | On a Linux node without X11, Wayland or a hardware GPU, run the [compute test](https://github.com/google/vrooom/blob/2ef10a0ffc3b4b6911dc14eec3b244b2014365b4/tests/compute_smoke.c), then a SAGE2 640 × 360 color chart and textured object. Verify known chart patches within two 8-bit values per channel, orientation, a visible depth occlusion and zero validation errors or warnings. Publish failed feature probes too. |
| CPU.1 · useful batch | Render eight independent views of a [Mori asset](../assets/world/mori/README.md) and a second asset with different materials. Match a hardware reference at fixed camera and exposure. Review silhouettes, normals, alpha edges and textures. Reordering jobs must preserve results within the approved per-fixture tolerance. |
| CPU.2 · multicore | On the same host compare 1, 2, 4, 8 and 12 threads and the process layouts above over at least 30 warm frames each. Record p50/p95 frame time, peak RSS, CPU utilization, throughput and image error. Target ≥2× throughput at eight threads versus one on the textured fixture. Profile before scaling out if it misses. |
| CPU.3 · recovery | Two workers complete a 100-frame batch while one is killed and restarted, one lease expires and an unrelated job is cancelled. Require exactly 100 accepted outputs, no stale overwrite and no published partials. A separate 30-frame temporal shot must match its uninterrupted replay after restart. |

Only CPU.0 needs to run before deciding whether a worker service is worthwhile. Compare actual elapsed time and cost per accepted frame with a GPU worker before provisioning a fleet. Software rendering cannot close the roadmap's native GPU qualification gates.
