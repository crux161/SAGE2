// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/core/core_screen_recording.c (914034f1880b).
// Copyright (c) 2025 Ramon Santamaria (@raysan5)
// Original license notice in ../../LICENSE.
#include "core.hpp"

#include "files.hpp"
#include <gif_lib.h>
#include <chrono>
#include <memory>

using namespace sample;

struct Demo final : Example {
    Point p{0, 225};
    float t{};
    int counter{}, written{};
    bool recording{}, pending{};
    GifFileType *gif{};
    std::string path;
    ~Demo() {
        if (gif)
            EGifCloseFile(gif, nullptr);
    }
    static void checked(int code) { require(code != GIF_ERROR, "GIF encoder failure"); }
    void begin(unsigned w, unsigned h) {
        if (capturing)
            path = std::string(capturing) + ".gif";
        else {
            auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
            path = dataPath(std::format("recording-{}.gif", stamp).c_str()).string();
        }
        int err{};
        gif = EGifOpenFileName(path.c_str(), !capturing, &err);
        require(gif, "open GIF");
        EGifSetGifVersion(gif, true);
        std::unique_ptr<ColorMapObject, decltype(&GifFreeMapObject)> palette(
            GifMakeMapObject(256, nullptr), GifFreeMapObject);
        require(bool(palette), "GIF palette");
        for (int j = 0; j < 256; j++)
            palette->Colors[j] = {GifByteType((j >> 5) * 255 / 7), GifByteType(((j >> 2) & 7) * 255 / 7),
                                  GifByteType((j & 3) * 85)};
        checked(EGifPutScreenDesc(gif, w, h, 8, 0, palette.get()));
        checked(EGifPutExtensionLeader(gif, APPLICATION_EXT_FUNC_CODE));
        checked(EGifPutExtensionBlock(gif, 11, "NETSCAPE2.0"));
        unsigned char loop[]{1, 0, 0};
        checked(EGifPutExtensionBlock(gif, 3, loop));
        checked(EGifPutExtensionTrailer(gif));
    }
    void stop() {
        recording = pending = false;
        if (!gif)
            return;
        int status = EGifCloseFile(gif, nullptr);
        gif = nullptr;
        checked(status);
        std::printf("Saved %d frames to %s\n", written, path.c_str());
    }
    bool needsPixels() const override { return pending; }
    void pixels(unsigned w, unsigned h, std::span<const uint8_t> bytes) override {
        pending = false;
        if (!gif)
            begin(w, h);
        if (w != unsigned(gif->SWidth) || h != unsigned(gif->SHeight)) {
            stop();
            return;
        }
        // Six nominal 60 Hz steps per frame, in hundredths of a second.
        unsigned char gce[]{4, 10, 0, 0};
        checked(EGifPutExtension(gif, GRAPHICS_EXT_FUNC_CODE, 4, gce));
        checked(EGifPutImageDesc(gif, 0, 0, w, h, false, nullptr));
        std::vector<GifByteType> row(w);
        for (unsigned y = 0; y < h; y++) {
            for (unsigned x = 0; x < w; x++) {
                size_t at = 4ull * (y * w + x);
                row[x] = (bytes[at] & 224) | ((bytes[at + 1] >> 3) & 28) | (bytes[at + 2] >> 6);
            }
            checked(EGifPutLine(gif, row.data(), w));
        }
        ++written;
        if (capturing && written == 3) {
            stop();
            int err{};
            auto reader = DGifOpenFileName(path.c_str(), &err);
            require(reader, "reopen recording");
            bool valid = DGifSlurp(reader) == GIF_OK && reader->ImageCount == 3 &&
                         reader->SWidth == int(w) && reader->SHeight == int(h);
            if (valid) {
                auto first = reader->SavedImages[0].RasterBits;
                valid = !std::equal(first, first + w * h, reader->SavedImages[2].RasterBits);
            }
            DGifCloseFile(reader, &err);
            require(valid, "expected three frames with motion");
        }
    }
    void fixture(Input &i, unsigned n) override {
        if (n == 72)
            i = key(SDL_SCANCODE_R, true);
    }
    static float wave(float seconds) { return 225 + 150 * std::sin(6.2831853f * seconds / 1.5f); }
    void update(const Input &i) override {
        t += i.dt;
        p.x += 800.f / 180;
        if (p.x > 800) {
            p.x = 0;
            t = 0;
        }
        p.y = wave(t);
        if (i.command() && i.pressed[SDL_SCANCODE_R]) {
            if (recording)
                stop();
            else {
                recording = true;
                counter = written = 0;
            }
        }
        if (recording && (++counter > 5 || capturing)) {
            pending = true;
            counter = 0;
        }
    }
    void draw(Canvas &c) const override {
        c.text({24, 20}, "Screen recording     /     Ctrl+R   Start or finish a GIF", 20);
        Point old{0, wave(0)};
        for (int j = 1; j <= 180; j++) {
            Point next{800 * j / 180.f, wave(j / 60.f)};
            c.line(old, next, 2, blue);
            old = next;
        }
        c.circle(p, 30, red);
        if (recording)
            c.text({30, 405}, std::format("Recording    /    {} frames", written), 17, red);
        else if (written)
            c.text({30, 405}, "Saved to the SAGE2 CoreExamples preferences directory", 17, green);
    }
    void verify() override {
        step(key(SDL_SCANCODE_R, true));
        for (int j = 0; j < 4; j++)
            step({});
        require(!needsPixels(), "capture cadence");
        step({});
        require(needsPixels() && p.y > 225, "capture and sine");
        step(key(SDL_SCANCODE_R, true));
        require(!recording && !needsPixels(), "stop recording");
    }
};

int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / core_screen_recording", demo);
}
