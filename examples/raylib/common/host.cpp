// SPDX-License-Identifier: Apache-2.0
#include "example.hpp"
#include "mac_restore.hpp"
#include "window_support.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <vector>
#include <thread>

namespace sample {
using sage2::window::Session;
static Sage2StringView view(std::string_view s) {
    return {s.data(), static_cast<uint32_t>(s.size()), 0};
}
static void tint(float (&out)[4], Color color, float alpha = 1) {
    for (int i = 0; i < 3; ++i) {
        float v = ((color >> (16 - i * 8)) & 255) / 255.f;
        out[i] = v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
    }
    out[3] = alpha;
}

struct Canvas::Context {
    Session &s;
    Sage2FontId font{};
    float scale = 1;
    explicit Context(Session &session) : s(session) {
        s.check(s.overlay.load_font_file(s.engine, view(EXAMPLE_FONT), &font), "load font");
    }
    ~Context() {
        (void)s.overlay.clear(s.engine);
        (void)s.overlay.destroy_font(s.engine, font);
    }
    void shape(uint32_t type, Point a, Point b, float param, Color color, Rect clip = {},
               float alpha = 1) {
        Sage2OverlayShape shape{
            type,
            param * scale,
            0,
            0,
            {a.x * scale, a.y * scale},
            {b.x * scale, b.y * scale},
            {},
            {clip.x * scale, clip.y * scale, (clip.x + clip.w) * scale, (clip.y + clip.h) * scale}};
        tint(shape.color, color, alpha);
        s.check(s.overlay.push_shape(s.engine, &shape), "push shape");
    }
    void paint(const Example &app, Point size = {800, 450}) {
        s.check(s.overlay.clear(s.engine), "clear overlay");
        Canvas canvas(*this);
        canvas.rect({-1, -1, size.x + 2, size.y + 2}, paper);
        app.draw(canvas);
    }
};
void Canvas::rect(Rect r, Color color, float radius, Rect clip) {
    ctx.shape(SAGE2_OVERLAY_RECT, {r.x + r.w / 2, r.y + r.h / 2}, {r.w / 2, r.h / 2}, radius, color,
              clip);
}
void Canvas::circle(Point p, float radius, Color color, Rect clip) {
    ctx.shape(SAGE2_OVERLAY_CIRCLE, p, {radius, radius}, 0, color, clip);
}
void Canvas::line(Point a, Point b, float thickness, Color color, float opacity) {
    ctx.shape(SAGE2_OVERLAY_LINE, a, b, thickness, color, {}, opacity);
}
void Canvas::outline(Rect r, Color color, float thickness) {
    Point a{r.x, r.y}, b{r.x + r.w, r.y}, c{r.x + r.w, r.y + r.h}, d{r.x, r.y + r.h};
    line(a, b, thickness, color);
    line(b, c, thickness, color);
    line(c, d, thickness, color);
    line(d, a, thickness, color);
}
void Canvas::text(Point p, std::string_view str, float size, Color color, bool centered) {
    if (str.empty())
        return;
    Sage2OverlayTextDesc desc{ctx.font,
                              p.x * ctx.scale,
                              p.y * ctx.scale,
                              size * ctx.scale,
                              0,
                              {},
                              centered ? SAGE2_TEXT_ALIGN_CENTER : SAGE2_TEXT_ALIGN_LEFT,
                              0};
    tint(desc.color, color);
    ctx.s.check(ctx.s.overlay.push_text(ctx.s.engine, &desc, view(str)), "push text");
}
float Canvas::width(std::string_view str, float size) {
    if (str.empty())
        return 0;
    float w, h;
    ctx.s.check(ctx.s.overlay.measure_text(ctx.s.engine, ctx.font, size, view(str), &w, &h),
                "measure text");
    return w;
}

namespace {
struct Video {
    SDL_Window *window{};
    SDL_Cursor *ibeam{};
    SDL_Gamepad *pad{};
    std::bitset<32> previous;
    void gamepad(Controls &controls, Input &in) {
        int count{};
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        auto id =
            ids && controls.padIndex >= 0 && controls.padIndex < count ? ids[controls.padIndex] : 0;
        SDL_free(ids);
        if (pad && SDL_GetGamepadID(pad) != id) {
            SDL_CloseGamepad(pad);
            pad = nullptr;
            previous.reset();
        }
        if (id && !pad)
            pad = SDL_OpenGamepad(id);
        if (!pad) {
            controls.rumble = false;
            return;
        }
        if (auto name = SDL_GetGamepadName(pad))
            in.padName = name;
        for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT && i < 32; i++)
            in.pad[i] = SDL_GetGamepadButton(pad, SDL_GamepadButton(i));
        in.padPressed = in.pad & ~previous;
        in.padReleased = previous & ~in.pad;
        previous = in.pad;
        for (int i = 0; i < 6; i++)
            in.axes[i] = SDL_GetGamepadAxis(pad, SDL_GamepadAxis(i)) / 32768.f;
        if (controls.rumble)
            SDL_RumbleGamepad(pad, 65535, 65535, 1000);
        controls.rumble = false;
    }
    bool loaded{};
    void open(const char *title) {
        sage2::window::ignore_saved_windows();
        if (*EXAMPLE_ICD && !std::getenv("VK_ICD_FILENAMES") && !std::getenv("VK_DRIVER_FILES"))
            SDL_setenv_unsafe("VK_DRIVER_FILES", EXAMPLE_ICD, 0);
        if (!SDL_Init(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());
        loaded = SDL_Vulkan_LoadLibrary(SAGE2_VULKAN_LIBRARY);
        if (!loaded)
            throw std::runtime_error(SDL_GetError());
        window = SDL_CreateWindow(title, 800, 450, SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!window)
            throw std::runtime_error(SDL_GetError());
        ibeam = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    }
    ~Video() {
        if (pad)
            SDL_CloseGamepad(pad);
        if (ibeam)
            SDL_DestroyCursor(ibeam);
        if (window)
            SDL_DestroyWindow(window);
        if (loaded)
            SDL_Vulkan_UnloadLibrary();
        SDL_Quit();
    }
};
struct Surface {
    Session &s;
    VkInstance instance{};
    VkSurfaceKHR surface{};
    bool attached{};
    void connect(SDL_Window *window) {
        if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface))
            throw std::runtime_error(SDL_GetError());
        s.check(s.graphics.attach_surface(s.engine, reinterpret_cast<uint64_t>(surface)), "attach");
        attached = true;
    }
    void disconnect() {
        if (attached)
            (void)s.graphics.detach_surface(s.engine);
        attached = false;
        if (surface)
            SDL_Vulkan_DestroySurface(instance, surface, nullptr);
        surface = {};
    }
    ~Surface() { disconnect(); }
};
Input poll(SDL_Window *window, float dt) {
    Input in;
    in.dt = dt;
    int w, h, pw, ph;
    if (!SDL_GetWindowSize(window, &w, &h) || !SDL_GetWindowSizeInPixels(window, &pw, &ph))
        throw std::runtime_error(SDL_GetError());
    in.extent = {float(std::max(1, w)), float(std::max(1, h))};
    in.pixels = {float(pw), float(ph)};
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            in.close = true;
            break;
        case SDL_EVENT_DROP_FILE:
            if (e.drop.data)
                in.files.emplace_back(e.drop.data);
            break;
        case SDL_EVENT_KEY_UP:
            in.released.set(e.key.scancode);
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!e.key.repeat)
                in.pressed.set(e.key.scancode);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            in.delta = in.delta + Point{e.motion.xrel, e.motion.yrel};
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button < 8)
                in.clicked.set(e.button.button);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            in.wheel += e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
            break;
        case SDL_EVENT_TEXT_INPUT:
            in.text += e.text.text;
            break;
        default:
            break;
        }
    }
    int devices{};
    auto ids = SDL_GetTouchDevices(&devices);
    for (int i = 0; ids && i < devices; ++i) {
        int count{};
        auto fingers = SDL_GetTouchFingers(ids[i], &count);
        for (int j = 0; fingers && j < count && in.touches.size() < 32; ++j)
            in.touches.push_back({fingers[j]->x * in.extent.x, fingers[j]->y * in.extent.y});
        SDL_free(fingers);
    }
    SDL_free(ids);
    auto buttons = SDL_GetMouseState(&in.mouse.x, &in.mouse.y);
    for (int i = 1; i < 8; ++i)
        in.buttons[i] = (buttons & SDL_BUTTON_MASK(i)) != 0;
    int count{};
    auto keys = SDL_GetKeyboardState(&count);
    for (int i = 0; i < std::min(count, int(SDL_SCANCODE_COUNT)); ++i)
        in.held[i] = keys[i];
    return in;
}
// Inspect actual Vulkan readback. A successful present alone would also pass
// if the renderer silently selected the preview pass and skipped our overlay.
void checkFrame(const char *path, const Sage2GraphicsFrame &frame) {
    std::ifstream file(path, std::ios::binary);
    std::string magic;
    uint32_t w{}, h{}, maxValue{};
    file >> magic >> w >> h >> maxValue;
    require(magic == "P6" && w == frame.width && h == frame.height && maxValue == 255 &&
                file.get() == '\n',
            "bad frame header");
    std::vector<unsigned char> rgb(size_t(w) * h * 3);
    require(bool(file.read(reinterpret_cast<char *>(rgb.data()), rgb.size())), "short capture");
    auto close = [](int a, int b) { return std::abs(a - b) < 8; };
    // The corner may contain grid lines or a status banner. Check coverage
    // across the image and require foreground distinct from the dominant fill.
    size_t light = 0, dark = 0;
    for (size_t i = 0; i < rgb.size(); i += 3) {
        auto matches = [&](Color color) {
            return close(rgb[i], color >> 16) && close(rgb[i + 1], (color >> 8) & 255) &&
                   close(rgb[i + 2], color & 255);
        };
        light += matches(paper);
        dark += matches(ink);
    }
    size_t canvas = std::max(light, dark), pixels = rgb.size() / 3;
    require(canvas > pixels / 20, "missing canvas");
    require(pixels - canvas > 100, "blank frame");
}
void SAGE2_CDECL customLog(void *user, Sage2LogLevel level, Sage2StringView message) noexcept {
    try {
        static_cast<Example *>(user)->log(level, {message.data, message.len});
    } catch (...) {
    }
}
void window(const char *title, Example &app, const char *capture) {
    Video video;
    video.open(title);
    app.native = video.window;
    app.capturing = capture;
    if (app.controls.resizable) {
        SDL_SetWindowResizable(video.window, true);
        SDL_SetWindowMinimumSize(video.window, 480, 300);
    }
    if (app.controls.gamepad && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        SDL_Log("Gamepad unavailable: %s", SDL_GetError());
    Session s(app.customLog() ? customLog : Session::log, &app);
    if (app.customLog())
        s.check(s.core.log(s.engine, SAGE2_LOG_INFO, view("SAGE2 example initialized")), "custom log");
    uint32_t count{};
    auto extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!extensions)
        throw std::runtime_error(SDL_GetError());
    s.create(reinterpret_cast<uint64_t>(SDL_Vulkan_GetVkGetInstanceProcAddr()),
             {extensions, extensions + count}, capture != nullptr);
    Surface surface{s, reinterpret_cast<VkInstance>(s.info().instance)};
    surface.connect(video.window);
    // The preview pass has no overlay. Use the composite pass with the smallest
    // allowed background buffer. The vector overlay stays at drawable resolution.
    Sage2RenderSettings settings{};
    s.check(s.lookdev.settings_get(s.engine, &settings), "read settings");
    settings.render_mode = SAGE2_RENDER_MODE_PATH_TRACE;
    settings.render_scale = .25f;
    settings.rays_per_pixel = settings.bounces_per_ray = 1;
    s.check(s.lookdev.settings_set(s.engine, &settings), "enable overlay");
    Canvas::Context context(s);
    using Clock = std::chrono::steady_clock;
    auto previous = Clock::now();
    unsigned frames = 0, fixtureTick = 72;
    Input fixture;
    fixture.mouse = {330, 218};
    if (capture) {
        // Advance the example clock before presenting three real window frames.
        for (int i = 0; i < 72; ++i) {
            auto in = fixture;
            app.fixture(in, i);
            app.step(in);
        }
    }
    if (capture && app.controls.resizable) {
        if (!SDL_SetWindowSize(video.window, 920, 510) || !SDL_SyncWindow(video.window))
            throw std::runtime_error(SDL_GetError());
    }
    while (!app.controls.quit) {
        auto start = Clock::now();
        float dt = std::chrono::duration<float>(start - previous).count();
        previous = start;
        auto input = poll(video.window, !frames || capture ? 1.f / 60 : dt);
        if (app.controls.gamepad)
            video.gamepad(app.controls, input);
        if (capture) {
            fixture.extent = input.extent;
            fixture.pixels = input.pixels;
            input = fixture;
            app.fixture(input, fixtureTick++);
        }
        app.step(input);
        if (app.controls.quit)
            break;
        if (!capture && app.controls.relative != SDL_GetWindowRelativeMouseMode(video.window))
            SDL_SetWindowRelativeMouseMode(video.window, app.controls.relative);
        if (app.controls.hideCursor == SDL_CursorVisible()) {
            if (app.controls.hideCursor)
                SDL_HideCursor();
            else
                SDL_ShowCursor();
        }
        if (app.controls.editing != SDL_TextInputActive(video.window)) {
            if (app.controls.editing)
                SDL_StartTextInput(video.window);
            else
                SDL_StopTextInput(video.window);
            SDL_SetCursor(app.controls.editing ? video.ibeam : SDL_GetDefaultCursor());
        }
        int width{}, height{};
        if (!SDL_GetWindowSizeInPixels(video.window, &width, &height))
            throw std::runtime_error(SDL_GetError());
        if (width <= 0 || height <= 0 ||
            (SDL_GetWindowFlags(video.window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED))) {
            SDL_Delay(app.controls.background ? 16 : 33);
            continue;
        }
        context.scale = width / input.extent.x;
        context.paint(app, input.extent);
        Sage2GraphicsFrame frame{};
        const bool save = capture && frames >= 2;
        auto status = s.graphics.draw(s.engine, width, height, save || app.needsPixels(), &frame);
        if (status == SAGE2_GRAPHICS_SURFACE_LOST) {
            surface.disconnect();
            surface.connect(video.window);
            continue;
        }
        s.check(status, "render");
        if (frame.skipped)
            continue;
        ++frames;
        if (app.needsPixels()) {
            std::vector<uint8_t> bytes(frame.captured_bytes);
            uint32_t count{};
            s.check(s.graphics.read_pixels(s.engine, bytes.data(), uint32_t(bytes.size()), &count),
                    "read recording");
            require(count == 4ull * frame.width * frame.height && count == bytes.size(),
                    "invalid recording frame");
            app.pixels(frame.width, frame.height, bytes);
        }
        if (save) {
            if (app.controls.resizable)
                require(input.extent.x != 800 || input.extent.y != 450, "resize not applied");
            s.capture(capture, frame);
            checkFrame(capture, frame);
            const auto seen = s.info();
            require(seen.sync_validation && !seen.validation_errors && !seen.validation_warnings,
                    "Vulkan validation messages");
            return;
        }
        if (app.controls.fps > 0)
            std::this_thread::sleep_until(start + std::chrono::duration<double>(1. / app.controls.fps));
    }
}
} // namespace
int run(int argc, char **argv, const char *title, Example &app) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--test") {
            Session s;
            Canvas::Context context(s);
            context.paint(app);
            uint32_t shapes{}, glyphs{};
            s.check(s.overlay.stats_get(s.engine, &shapes, &glyphs), "batch statistics");
            require(shapes > 1 || glyphs > 0, "empty example");
            app.verify();
            context.scale = 2;
            context.paint(app);
            std::printf("PASS %s (%u shapes, %u glyphs)\n", title, shapes, glyphs);
        } else if (argc == 3 && std::string_view(argv[1]) == "--capture")
            window(title, app, argv[2]);
        else if (argc == 1)
            window(title, app, nullptr);
        else
            throw std::runtime_error("expected --test or --capture FILE.ppm");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s: %s\n", title, e.what());
        return 1;
    }
}
} // namespace sample
