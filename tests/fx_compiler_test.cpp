// SPDX-License-Identifier: Apache-2.0
// Headless: bundled effects compile, malformed and hostile ones are refused with a readable log.
#include "render/reshade_fx_compile.hpp"
#include "check.h"
#include <cstdio>
#include <fstream>
#include <string>

using namespace sage2::render::fx;
namespace fs = std::filesystem;

namespace {
fs::path g_bundled, g_effects, g_output;

CompiledEffect compile(const fs::path& file, std::uint32_t width = 1280, std::uint32_t height = 720, bool deep = false) {
    CompileRequest request;
    request.file = file; request.width = width; request.height = height;
    request.include_paths = {g_bundled}; request.deep_color = deep;
    return compile_effect(request);
}
void expect_failure(const fs::path& file, const char* fragment) {
    const auto result = compile(file);
    std::printf("%s -> %s", file.filename().string().c_str(), result.log.c_str());
    CHECK(!result.ok);
    CHECK(result.log.find("error") != std::string::npos);
    CHECK(result.log.find(fragment) != std::string::npos);
}
fs::path write_temp(const char* name, const std::string& text) {
    const auto path = g_output / name;
    std::ofstream{path, std::ios::binary} << text;
    return path;
}
void write_spirv(const std::string& effect, const CompiledEffect& compiled) {
    for (const auto& [entry, words] : compiled.spirv) {
        CHECK(words.size() > 5 && words[0] == 0x07230203u);
        std::ofstream file{g_output / (effect + "." + entry + ".spv"), std::ios::binary};
        file.write(reinterpret_cast<const char*>(words.data()), static_cast<std::streamsize>(words.size() * 4));
        CHECK(file.good());
    }
}
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 4);
    g_bundled = argv[1]; g_effects = argv[2]; g_output = argv[3];
    fs::remove_all(g_output);
    fs::create_directories(g_output);

    int effects = 0;
    for (const auto& entry : fs::directory_iterator{g_bundled}) {
        if (entry.path().extension() != ".fx") continue;
        const auto result = compile(entry.path());
        std::printf("%s: %zu passes entry points, %.2f ms\n%s", entry.path().filename().string().c_str(), result.spirv.size(),
                    static_cast<double>(result.milliseconds), result.log.c_str());
        CHECK(result.ok && result.log.empty()); // bundled effects are warning-free
        CHECK(!result.module.techniques.empty() && !result.module.uniforms.empty());
        CHECK(result.dependencies.size() >= 3); // itself and both headers
        write_spirv(entry.path().stem().string(), result);
        // On a 10-bit back buffer bundled effects convert colours themselves, so they never force the 8-bit path.
        const auto deep = compile(entry.path(), 1280, 720, true);
        CHECK(deep.ok && deep.log.empty() && !wants_srgb_back_buffer(deep.module));
        write_spirv(entry.path().stem().string() + "_deep", deep);
        ++effects;
    }
    CHECK(effects >= 6);

    const auto features = compile(g_effects / "features.fx");
    std::printf("%s", features.log.c_str());
    CHECK(features.ok);
    write_spirv("features", features);
    const auto& m = features.module;
    CHECK(m.techniques.size() == 1 && m.techniques[0].passes.size() == 5);
    CHECK(m.techniques[0].passes[0].cs_entry_point.size() && m.techniques[0].passes[2].stencil_enable);
    CHECK(annotation_text(m.techniques[0], "ui_label") == "Feature coverage");
    const auto uniform = [&](const char* name) -> const reshadefx::effect::uniform& {
        for (const auto& u : m.uniforms) if (u.name == name) return u;
        CHECK(!"uniform exists");
        std::abort();
    };
    CHECK(annotation_text(uniform("Gain"), "ui_type") == "slider");
    CHECK(annotation_number(uniform("Gain"), "ui_max") == 2.0f);
    CHECK(uniform("Gain").initializer_value.as_float[0] == 1.0f);
    CHECK(uniform("Weights").type.is_array() && uniform("Weights").type.array_length == 3);
    CHECK(annotation_text(uniform("Mode"), "ui_items") == std::string("Additive\0Replace\0", 17));
    bool discards = false, plain = true;
    for (const auto& [entry, words] : features.spirv) {
        if (entry.find("Mark") != std::string::npos) discards = can_discard(words);
        if (entry.find("Fill") != std::string::npos) plain = can_discard(words);
    }
    CHECK(discards && !plain);

    CHECK(wants_srgb_back_buffer(features.module)); // its Fill pass
    const std::string quad = "void V(uint id : SV_VertexID, out float4 p : SV_Position) { p = float4(id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1); }\n"
                             "texture T : COLOR;\n";
    const auto reads = compile(write_temp("reads_srgb.fx", quad + "sampler S { Texture = T; SRGBTexture = true; };\nfloat4 P(float4 p : SV_Position) : SV_Target { return tex2D(S, 0.5); }\n"
                                                                  "technique A { pass { VertexShader = V; PixelShader = P; } }\n"), 1280, 720, true);
    const auto writes = compile(write_temp("writes_srgb.fx", quad + "float4 P(float4 p : SV_Position) : SV_Target { return 0.5; }\n"
                                                                    "technique A { pass { VertexShader = V; PixelShader = P; SRGBWriteEnable = true; } }\n"), 1280, 720, true);
    CHECK(reads.ok && writes.ok && wants_srgb_back_buffer(reads.module) && wants_srgb_back_buffer(writes.module));

    // Buffer size reaches texture dimensions.
    const auto small = compile(g_bundled / "SAGE_Bloom.fx", 640, 360);
    CHECK(small.ok && small.module.textures.size() >= 5);
    for (const auto& t : small.module.textures) if (t.name == "Level1") CHECK(t.width == 320 && t.height == 180);

    expect_failure(g_effects / "missing.fx", "cannot open effect file");
    expect_failure(g_effects / "broken.fx", "undeclared_value");
    CHECK(compile(g_effects / "broken.fx").log.find("broken.fx(4") != std::string::npos); // file and line
    expect_failure(g_effects / "escape.fx", "outside the configured");
    expect_failure(g_effects / "escape_absolute.fx", "outside the configured");
    expect_failure(g_effects / "oversized.fx", "the limit is 8192");
    expect_failure(g_effects / "dispatch.fx", "dispatches 60000x60000x1");
    expect_failure(g_effects / "recursive.fx", "recursive #include");

    // A link inside the directory that leads out of it is an escape too.
    std::error_code ec;
    fs::create_symlink(fs::canonical(g_effects / "../outside/secret.fxh"), g_output / "link.fxh", ec);
    if (!ec) expect_failure(write_temp("symlink.fx", "#include \"link.fxh\"\ntechnique T { }\n"), "outside the configured");
    expect_failure(write_temp("deep.fx", "float x = " + std::string(20000, '(') + "1" + std::string(20000, ')') + ";\n"), "nested too deeply");
    expect_failure(write_temp("unary.fx", "float x = " + std::string(20000, '-') + "1;\n"), "nested too deeply");
    expect_failure(write_temp("binary.fx", std::string("\x00\xff\x01{\"\\", 6) + "\n"), "error");
    expect_failure(write_temp("empty_body.fx", "technique T { pass { VertexShader = Nope; } }\n"), "Nope");
    expect_failure(write_temp("large.fx", std::string(3u << 20, ' ') + "\n"), "larger than");
    std::puts("PASS fx compiler");
    return 0;
}
