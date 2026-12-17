/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SAGE2_GRAPHICS_ABI_H
#define SAGE2_GRAPHICS_ABI_H
#include "sage2_abi.h"
#define SAGE2_GRAPHICS_ABI_VERSION UINT32_C(1)
#define SAGE2_GRAPHICS_UNSUPPORTED ((Sage2Result)200)
#define SAGE2_GRAPHICS_ERROR ((Sage2Result)201)
#define SAGE2_GRAPHICS_SURFACE_LOST ((Sage2Result)202)
#define SAGE2_GRAPHICS_STATE ((Sage2Result)203)

typedef struct Sage2GraphicsConfig {
    uint32_t abi_version, struct_size;
    uint64_t get_instance_proc_addr; /* Borrowed PFN_vkGetInstanceProcAddr bits; loader must outlive renderer. */
    const Sage2StringView* extensions; /* Borrowed array, copied during create. */
    uint32_t extension_count;
    uint32_t enable_validation; /* 0/1; 1 requires validation + synchronization validation. */
} Sage2GraphicsConfig;
typedef struct Sage2GraphicsInfo {
    uint32_t abi_version, struct_size;
    uint64_t instance; /* Borrowed native VkInstance bits, never an owning pointer. */
    uint32_t api_version, driver_version, vendor_id, device_id;
    uint32_t dynamic_rendering, synchronization2, runtime_descriptor_array;
    uint32_t partially_bound, nonuniform_sampled_images, max_sampled_images;
    uint32_t portability_enumeration, portability_subset, validation_enabled, sync_validation;
    uint64_t frames, draw_calls, swapchain_rebuilds, surface_attaches;
    uint64_t validation_errors, validation_warnings, vma_bytes;
    char device_name[256]; /* NUL-terminated UTF-8 in caller-owned POD storage. */
    char diagnostic[512];
} Sage2GraphicsInfo;
typedef struct Sage2GraphicsFrame {
    uint64_t frame_index;
    uint32_t width, height, draw_count, skipped, captured_bytes, reserved;
} Sage2GraphicsFrame;
typedef struct Sage2SceneItem {
    Sage2Entity entity;
    Sage2Transform transform;
    Sage2Renderable renderable;
    uint32_t has_renderable, reserved;
} Sage2SceneItem;

/* Owner-thread operations. Surface ownership stays with SDL/Qt. detach must
 * finish before a host destroys/replaces its surface. destroy releases all demo
 * entities/assets and device resources before the host unloads the loader.
 * Engine ABI v1 and managed gameplay remain independent of Vulkan types.
 * Query mode: NULL array + capacity=0 returns required count successfully.
 * Insufficient nonquery capacity leaves buffers/counts unchanged.
 * read_pixels returns the last requested GPU capture as tightly packed RGBA8.
 * create builds the instance and queries devices; attach creates a presentable
 * device/swapchain and engine-owned demo resources. draw(0,0) suspends cleanly.
 */
typedef struct Sage2GraphicsApi {
    uint32_t abi_version, struct_size;
    Sage2Result (SAGE2_CDECL *create)(Sage2Engine, const Sage2GraphicsConfig*);
    Sage2Result (SAGE2_CDECL *destroy)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *attach_surface)(Sage2Engine, uint64_t surface);
    Sage2Result (SAGE2_CDECL *detach_surface)(Sage2Engine);
    Sage2Result (SAGE2_CDECL *draw)(Sage2Engine, uint32_t width, uint32_t height, uint32_t capture, Sage2GraphicsFrame*);
    Sage2Result (SAGE2_CDECL *info)(Sage2Engine, Sage2GraphicsInfo*);
    Sage2Result (SAGE2_CDECL *read_pixels)(Sage2Engine, uint8_t*, uint32_t capacity, uint32_t* required);
    Sage2Result (SAGE2_CDECL *scene_items)(Sage2Engine, Sage2SceneItem*, uint32_t capacity, uint32_t* required);
    Sage2Result (SAGE2_CDECL *asset_items)(Sage2Engine, Sage2AssetInfo*, uint32_t capacity, uint32_t* required);
} Sage2GraphicsApi;
#ifdef __cplusplus
extern "C" {
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_graphics_api(uint32_t, uint32_t, Sage2GraphicsApi*) noexcept;
}
static_assert(sizeof(Sage2GraphicsConfig)==32 && sizeof(Sage2GraphicsInfo)==896, "Graphics POD layout");
static_assert(sizeof(Sage2GraphicsFrame)==32 && sizeof(Sage2SceneItem)==72 && sizeof(Sage2GraphicsApi)==80, "Graphics table layout");
#else
SAGE2_EXPORT Sage2Result SAGE2_CDECL sage2_get_graphics_api(uint32_t, uint32_t, Sage2GraphicsApi*);
_Static_assert(sizeof(Sage2GraphicsConfig)==32 && sizeof(Sage2GraphicsInfo)==896, "Graphics POD layout");
_Static_assert(sizeof(Sage2GraphicsFrame)==32 && sizeof(Sage2SceneItem)==72 && sizeof(Sage2GraphicsApi)==80, "Graphics table layout");
#endif
#endif
