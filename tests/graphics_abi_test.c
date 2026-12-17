/* SPDX-License-Identifier: Apache-2.0 */
#include <sage2/sage2_graphics_abi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); return 1; } } while(0)
int main(void) {
    Sage2EngineApi core; Sage2GraphicsApi api, sentinel;
    memset(&api,0xA5,sizeof(api)); sentinel=api;
    REQUIRE(sage2_get_graphics_api(99,sizeof(api),&api)==SAGE2_ERROR_ABI_VERSION);
    REQUIRE(memcmp(&api,&sentinel,sizeof(api))==0);
    REQUIRE(sage2_get_graphics_api(1,sizeof(api)-1,&api)==SAGE2_ERROR_BUFFER_SIZE);
    REQUIRE(memcmp(&api,&sentinel,sizeof(api))==0);
    REQUIRE(sage2_get_graphics_api(1,sizeof(api),NULL)==SAGE2_ERROR_ARGUMENT);
    REQUIRE(sage2_get_graphics_api(1,sizeof(api),&api)==SAGE2_OK);
    REQUIRE(sage2_get_engine_api(1,sizeof(core),&core)==SAGE2_OK);
    Sage2Engine engine=0;
    Sage2EngineConfig config={1,sizeof(config),32,32,NULL,NULL};
    REQUIRE(core.create(&config,&engine)==SAGE2_OK);
    Sage2GraphicsFrame frame; memset(&frame,0xA5,sizeof(frame));
    Sage2GraphicsFrame original=frame;
    REQUIRE(api.draw(engine,800,600,0,&frame)==SAGE2_GRAPHICS_STATE);
    REQUIRE(memcmp(&frame,&original,sizeof(frame))==0);
#ifdef _WIN32
    HMODULE loader=LoadLibraryA(SAGE2_VULKAN_LIBRARY);
    REQUIRE(loader!=NULL);
    uint64_t proc=(uint64_t)(uintptr_t)GetProcAddress(loader,"vkGetInstanceProcAddr");
#else
    void* loader=dlopen(SAGE2_VULKAN_LIBRARY,RTLD_NOW|RTLD_LOCAL);
    REQUIRE(loader!=NULL);
    uint64_t proc=(uint64_t)(uintptr_t)dlsym(loader,"vkGetInstanceProcAddr");
#endif
    REQUIRE(proc!=0);
    const Sage2StringView extensions[]={ {"VK_KHR_surface",14,0},
#ifdef __APPLE__
        {"VK_EXT_metal_surface",20,0}
#elif defined(_WIN32)
        {"VK_KHR_win32_surface",20,0}
#else
        {"VK_KHR_xcb_surface",18,0}
#endif
    };
    Sage2GraphicsConfig graphics={1,sizeof(graphics),proc,extensions,2,1};
    REQUIRE(api.create(engine,&graphics)==SAGE2_OK);
    REQUIRE(api.create(engine,&graphics)==SAGE2_GRAPHICS_STATE);
    Sage2GraphicsInfo info;
    REQUIRE(api.info(engine,&info)==SAGE2_OK);
    printf("device=%s api=%u.%u.%u vendor=%x device=%x driver=%u max-sampled=%u portability=%u/%u\n",info.device_name,
        info.api_version>>22,(info.api_version>>12)&1023,info.api_version&4095,info.vendor_id,info.device_id,
        info.driver_version,info.max_sampled_images,info.portability_enumeration,info.portability_subset);
    REQUIRE(info.instance && info.api_version>=((1u<<22)|(3u<<12)));
    REQUIRE(info.dynamic_rendering && info.synchronization2 && info.runtime_descriptor_array && info.partially_bound && info.nonuniform_sampled_images);
    REQUIRE(info.max_sampled_images>=16 && info.validation_enabled && info.sync_validation && !info.validation_errors && !info.validation_warnings);
#ifdef __APPLE__
    REQUIRE(info.portability_enumeration && info.portability_subset);
#endif
    uint32_t count=999;
    REQUIRE(api.scene_items(engine,NULL,0,&count)==SAGE2_OK && count==0);
    Sage2Entity entity; REQUIRE(core.entity_create(engine,&entity)==SAGE2_OK);
    REQUIRE(api.scene_items(engine,NULL,0,&count)==SAGE2_OK && count==1);
    Sage2SceneItem item; memset(&item,0xA5,sizeof(item)); Sage2SceneItem saved=item;
    count=999;
    REQUIRE(api.scene_items(engine,&item,0,&count)==SAGE2_ERROR_BUFFER_SIZE);
    REQUIRE(count==999 && memcmp(&item,&saved,sizeof(item))==0);
    REQUIRE(api.scene_items(engine,&item,1,&count)==SAGE2_OK && count==1 && item.entity==entity && !item.has_renderable);
    Sage2AssetData data={100,7}; Sage2AssetHandle handle;
    REQUIRE(core.asset_create(engine,123,SAGE2_ASSET_MESH,&data,&handle)==SAGE2_OK);
    REQUIRE(api.asset_items(engine,NULL,0,&count)==SAGE2_OK && count==1);
    Sage2AssetInfo asset;
    REQUIRE(api.asset_items(engine,&asset,1,&count)==SAGE2_OK && asset.handle==handle && asset.guid==123);
    REQUIRE(api.attach_surface(engine,0)==SAGE2_ERROR_ARGUMENT);
    REQUIRE(api.draw(engine,0,0,0,&frame)==SAGE2_GRAPHICS_STATE);
    REQUIRE(api.destroy(engine)==SAGE2_OK);
    REQUIRE(api.destroy(engine)==SAGE2_GRAPHICS_STATE);
    /* Device-less destruction cannot erase unrelated user assets/entities. */
    REQUIRE(core.asset_get_info(engine,handle,&asset)==SAGE2_OK);
    REQUIRE(core.destroy(engine)==SAGE2_OK);
#ifdef _WIN32
    FreeLibrary(loader);
#else
    dlclose(loader);
#endif
    puts("PASS strict C11 graphics extension, physical capabilities, sized tables and snapshots");
    return 0;
}
