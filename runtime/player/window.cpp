// SPDX-License-Identifier: Apache-2.0
#include "../common/window_support.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <chrono>
#include <thread>
using sage2::window::Session;
int run_window(int argc, char** argv) {
    bool test=false;
    std::filesystem::path captures="captures/sdl";
    for (int i=1;i<argc;++i) {
        if (std::string(argv[i])=="--self-test") test=true;
        else if (std::string(argv[i])=="--capture-dir" && i+1<argc) captures=argv[++i];
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    if (!SDL_Vulkan_LoadLibrary(SAGE2_VULKAN_LIBRARY)) throw std::runtime_error(SDL_GetError());
    auto window=SDL_CreateWindow("SAGE2 · SDL3 Vulkan player", 800, 600,
        SDL_WINDOW_VULKAN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) throw std::runtime_error(SDL_GetError());
    int result=0;
    {
        Session session;
        VkSurfaceKHR surface{};
        bool attached=false;
        try {
            Uint32 count{}; auto extensions=SDL_Vulkan_GetInstanceExtensions(&count);
            if (!extensions) throw std::runtime_error(SDL_GetError());
            session.create(reinterpret_cast<std::uint64_t>(SDL_Vulkan_GetVkGetInstanceProcAddr()),
                           std::vector<const char*>(extensions, extensions+count), test);
            const auto instance=reinterpret_cast<VkInstance>(session.info().instance);
            auto attach=[&] {
                if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) throw std::runtime_error(SDL_GetError());
                session.check(session.graphics.attach_surface(session.engine, reinterpret_cast<std::uint64_t>(surface)), "attach SDL surface");
                attached=true;
            };
            auto detach=[&] {
                if (attached) session.check(session.graphics.detach_surface(session.engine), "detach SDL surface");
                attached=false;
                if (surface) SDL_Vulkan_DestroySurface(instance, surface, nullptr);
                surface={};
            };
            attach();
            bool running=true; unsigned tick=0, suspended=0;
            while (running) {
                SDL_Event event{};
                while (SDL_PollEvent(&event)) if (event.type==SDL_EVENT_QUIT ||
                    (event.type==SDL_EVENT_KEY_DOWN && event.key.key==SDLK_ESCAPE)) running=false;
                ++tick;
                if (test && tick==35) SDL_SetWindowSize(window, 960, 640);
                if (test && tick==60) SDL_MinimizeWindow(window);
                if (test && tick==67) SDL_RestoreWindow(window);
                if (test && tick==90) { detach(); attach(); }
                int width{},height{}; SDL_GetWindowSizeInPixels(window,&width,&height);
                // Explicit suspension is tested even when the WM declines minimize (e.g. CI).
                if ((SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED) || (test && tick>=60 && tick<67)) width=height=0;
                const bool capture=test && (tick==25 || tick==50 || tick==110);
                Sage2GraphicsFrame frame{};
                auto status=session.graphics.draw(session.engine,static_cast<std::uint32_t>(width),static_cast<std::uint32_t>(height),capture?1:0,&frame);
                if (status==SAGE2_GRAPHICS_SURFACE_LOST) { detach(); attach(); continue; }
                session.check(status,"SDL draw");
                if (frame.skipped) ++suspended;
                if (capture && frame.captured_bytes) session.capture(captures/(std::to_string(tick)+".ppm"),frame);
                if (test && tick>=120) { session.finish(captures,suspended); running=false; }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            detach();
            session.check(session.graphics.destroy(session.engine),"graphics destroy");
            std::puts("PASS SDL3 Vulkan window and orderly surface/device teardown");
        } catch (const std::exception& e) {
            std::fprintf(stderr,"SDL window: %s\n",e.what()); result=1;
            if (attached) (void)session.graphics.detach_surface(session.engine);
            if (surface) SDL_Vulkan_DestroySurface(reinterpret_cast<VkInstance>(session.info().instance),surface,nullptr);
            (void)session.graphics.destroy(session.engine);
        }
    }
    SDL_DestroyWindow(window); SDL_Vulkan_UnloadLibrary(); SDL_Quit();
    return result;
}
