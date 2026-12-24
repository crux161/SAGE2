// SPDX-License-Identifier: Apache-2.0
#include "reshade_fx_compile.hpp"
#include <open_guard.hpp>
#include <effect_codegen.hpp>
#include <effect_parser.hpp>
#include <effect_preprocessor.hpp>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>

namespace sage2::render::fx {
namespace {

namespace rfx = reshadefx::effect;

// The recursive-descent parser has no depth limit of its own, so refuse input that could exhaust
// the stack: bracket depth, runs of prefix operators, and long ?: or else-if chains.
bool nesting_ok(const std::string& source, std::uint32_t limit) noexcept {
    std::uint32_t depth = 0, prefix = 0, ternary = 0, chain = 0;
    bool quoted = false;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char c = source[i];
        if (quoted) {
            if (c == '\\') ++i;
            else if (c == '"') quoted = false;
            continue;
        }
        switch (c) {
        case '"': quoted = true; break;
        case '(': case '[': case '{': if (++depth > limit) return false; break;
        case ')': case ']': case '}': depth -= depth > 0; break;
        case ';': ternary = 0; break;
        case '?': if (++ternary > limit) return false; break;
        case 'e':
            if (source.compare(i, 4, "else") == 0 && ++chain > 64 * limit) return false;
            break;
        default: break;
        }
        if (c == '-' || c == '+' || c == '!' || c == '~') { if (++prefix > limit) return false; }
        else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') prefix = 0;
    }
    return true;
}

std::string macro_float(float value) {
    char text[48];
    std::snprintf(text, sizeof text, "%.6f", static_cast<double>(value));
    return text;
}

bool check_limits(CompiledEffect& out, const CompileRequest& request) {
    const auto& limits = request.limits;
    auto& m = out.module;
    bool ok = true;
    auto fail = [&](const std::string& text) { out.log += "error: " + text + "\n"; ok = false; };
    const auto over = [](std::size_t value, std::uint32_t limit) { return std::to_string(value) + " (limit " + std::to_string(limit) + ")"; };

    if (m.textures.size() > limits.textures) fail("too many textures: " + over(m.textures.size(), limits.textures));
    if (m.samplers.size() > limits.samplers) fail("too many samplers: " + over(m.samplers.size(), limits.samplers));
    if (m.techniques.size() > limits.techniques) fail("too many techniques: " + over(m.techniques.size(), limits.techniques));
    if (m.total_uniform_size > limits.uniform_bytes) fail("uniforms need too many bytes: " + over(m.total_uniform_size, limits.uniform_bytes));

    std::uint64_t bytes = 0;
    for (auto& t : m.textures) {
        if (!t.semantic.empty()) {
            if (t.semantic != "COLOR" && t.semantic != "DEPTH")
                out.log += "warning: " + t.name + ": unknown texture semantic '" + t.semantic + "', reads return zero\n";
            if (t.render_target || t.storage_access) fail(t.name + ": a texture with a semantic cannot be written");
            continue;
        }
        const bool volume = t.type == rfx::texture_type::texture_3d;
        const auto dimension = volume ? limits.texture_dimension_3d : limits.texture_dimension;
        if (!t.width || !t.height || !t.depth || t.width > dimension || t.height > dimension || t.depth > dimension) {
            fail("texture " + t.name + " is " + std::to_string(t.width) + "x" + std::to_string(t.height) + "x" + std::to_string(t.depth) +
                 ", the limit is " + std::to_string(dimension) + " per axis");
            continue;
        }
        const auto texel = texel_bytes(t.format);
        if (!texel) { fail("texture " + t.name + " has an unsupported format"); continue; }
        std::uint16_t levels = 1;
        for (auto size = std::max({t.width, t.height, std::uint32_t{t.depth}}); size > 1; size >>= 1) ++levels;
        t.levels = std::clamp<std::uint16_t>(t.levels, 1, levels);
        const auto top = std::uint64_t{t.width} * t.height * t.depth * texel;
        bytes += t.levels > 1 ? top + top / 3 : top;
    }
    if (bytes > limits.texture_bytes)
        fail("textures need " + std::to_string(bytes >> 20) + " MiB, the limit is " + std::to_string(limits.texture_bytes >> 20) + " MiB per effect");

    const auto find_texture = [&](const std::string& name) {
        return std::find_if(m.textures.begin(), m.textures.end(), [&](const rfx::texture& t) { return t.unique_name == name; });
    };
    for (const auto& s : m.storages) {
        const auto t = find_texture(s.texture_name);
        if (t == m.textures.end() || s.level >= t->levels) fail("storage " + s.name + " refers to a missing mip level");
    }
    for (const auto& tech : m.techniques) {
        if (tech.passes.size() > limits.passes) fail("technique " + tech.name + " has too many passes: " + over(tech.passes.size(), limits.passes));
        for (const auto& p : tech.passes) {
            if (p.cs_entry_point.empty()) {
                if (p.num_vertices > limits.vertices) fail("technique " + tech.name + " draws too many vertices: " + over(p.num_vertices, limits.vertices));
                if (p.viewport_width > limits.texture_dimension || p.viewport_height > limits.texture_dimension) fail("technique " + tech.name + " has an oversized viewport");
            } else {
                const std::uint32_t groups[3] = {p.viewport_width, p.viewport_height, p.viewport_dispatch_z};
                if (*std::max_element(groups, groups + 3) > limits.dispatch_axis ||
                    std::uint64_t{groups[0]} * groups[1] > limits.dispatch_groups || std::uint64_t{groups[0]} * groups[1] * groups[2] > limits.dispatch_groups)
                    fail("technique " + tech.name + " dispatches " + std::to_string(groups[0]) + "x" + std::to_string(groups[1]) + "x" + std::to_string(groups[2]) +
                         " groups, the limit is " + std::to_string(limits.dispatch_groups));
            }
        }
    }
    return ok;
}

} // namespace

std::uint32_t texel_bytes(rfx::texture_format format) noexcept {
    switch (format) {
    case rfx::texture_format::r8: return 1;
    case rfx::texture_format::r16: case rfx::texture_format::r16f: case rfx::texture_format::rg8: return 2;
    case rfx::texture_format::r32f: case rfx::texture_format::r32u: case rfx::texture_format::r32i: case rfx::texture_format::rg16:
    case rfx::texture_format::rg16f: case rfx::texture_format::rgba8: case rfx::texture_format::rgb10a2: case rfx::texture_format::rg11b10f: return 4;
    case rfx::texture_format::rg32f: case rfx::texture_format::rgba16: case rfx::texture_format::rgba16f: return 8;
    case rfx::texture_format::rgba32f: case rfx::texture_format::rgba32u: case rfx::texture_format::rgba32i: return 16;
    default: return 0;
    }
}

// Upstream keeps the helper functions of every entry point in each module, so follow the calls.
bool can_discard(const std::vector<std::uint32_t>& spirv) noexcept {
    struct Function { std::uint32_t id{}; bool kills{}, reached{}; std::vector<std::uint32_t> calls; };
    std::vector<Function> functions;
    std::vector<std::uint32_t> pending;
    for (std::size_t i = 5; i < spirv.size();) {
        const auto op = spirv[i] & 0xffffu, words = spirv[i] >> 16;
        if (!words || i + words > spirv.size()) return true;
        if (op == 15u && words > 2) pending.push_back(spirv[i + 2]);              // EntryPoint
        else if (op == 54u && words > 2) functions.push_back({spirv[i + 2], false, false, {}}); // Function
        else if (op == 57u && words > 3 && !functions.empty()) functions.back().calls.push_back(spirv[i + 3]);
        else if ((op == 252u || op == 4416u || op == 5380u) && !functions.empty()) functions.back().kills = true;
        i += words;
    }
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        for (auto& f : functions) {
            if (f.id != id || f.reached) continue;
            if (f.kills) return true;
            f.reached = true;
            pending.insert(pending.end(), f.calls.begin(), f.calls.end());
        }
    }
    return false;
}

bool wants_srgb_back_buffer(const reshadefx::effect::effect_module& m) noexcept {
    const auto is_back_buffer = [&](const std::string& unique_name) {
        return std::any_of(m.textures.begin(), m.textures.end(), [&](const auto& t) { return t.unique_name == unique_name && t.semantic == "COLOR"; });
    };
    for (const auto& technique : m.techniques)
        for (const auto& p : technique.passes) {
            if (p.srgb_write_enable && p.cs_entry_point.empty() && p.render_target_names[0].empty()) return true;
            for (const auto& b : p.texture_bindings) if (b.srgb && is_back_buffer(m.samplers[b.index].texture_name)) return true;
        }
    return false;
}

CompiledEffect compile_effect(const CompileRequest& request) {
    const auto start = std::chrono::steady_clock::now();
    CompiledEffect out;
    const auto finish = [&]() -> CompiledEffect {
        out.milliseconds = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        return std::move(out);
    };

    std::error_code ec;
    const auto file = std::filesystem::canonical(request.file, ec);
    if (ec || !std::filesystem::is_regular_file(file, ec)) {
        out.log = "error: cannot open effect file '" + request.file.string() + "'\n";
        return finish();
    }
    out.dependencies.push_back(file);

    OpenPolicy policy;
    policy.roots.push_back(file.parent_path());
    for (const auto& path : request.include_paths)
        if (auto root = std::filesystem::canonical(path, ec); !ec) policy.roots.push_back(std::move(root));

    std::string source;
    {
        reshadefx::preprocessor pp;
        const auto define = [&](const char* name, const std::string& value) { pp.add_macro_definition(name, value); };
        define("__RESHADE__", "60000");
        define("__RESHADE_PERMUTATION__", "0");
        define("__RESHADE_PERFORMANCE_MODE__", "0");
        define("__SAGE2__", "1");
        define("__VENDOR__", std::to_string(request.vendor));
        define("__DEVICE__", std::to_string(request.device));
        define("__RENDERER__", std::to_string(0x20000 | 0x1300)); // Vulkan 1.3
        define("__APPLICATION__", "0");
        define("BUFFER_WIDTH", std::to_string(request.width));
        define("BUFFER_HEIGHT", std::to_string(request.height));
        define("BUFFER_RCP_WIDTH", "(1.0 / BUFFER_WIDTH)");
        define("BUFFER_RCP_HEIGHT", "(1.0 / BUFFER_HEIGHT)");
        define("BUFFER_COLOR_SPACE", "1");  // sRGB, non-linear
        define("BUFFER_COLOR_FORMAT", request.deep_color ? "24" : "28"); // RGB10A2, RGBA8
        define("BUFFER_COLOR_BIT_DEPTH", request.deep_color ? "10" : "8");
        // The engine writes DEPTH so that the stock linearisation yields view distance / far plane.
        const auto user = [&](std::string_view name) {
            return std::any_of(request.definitions.begin(), request.definitions.end(), [&](const auto& d) { return d.first == name; });
        };
        const std::pair<const char*, std::string> depth[] = {
            {"RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN", "0"}, {"RESHADE_DEPTH_INPUT_IS_REVERSED", "1"},
            {"RESHADE_DEPTH_INPUT_IS_LOGARITHMIC", "0"}, {"RESHADE_DEPTH_LINEARIZATION_FAR_PLANE", macro_float(request.depth_far)}};
        for (const auto& [name, value] : depth)
            if (!user(name)) define(name, value);
        for (const auto& [name, value] : request.definitions)
            if (!name.empty()) define(name.c_str(), value.empty() ? "1" : value);
        for (std::size_t i = 1; i < policy.roots.size(); ++i) pp.add_include_path(policy.roots[i]);
        pp.append_string("#define tex2Doffset(s, coords, offset) tex2D(s, coords, offset)\n"
                         "#define tex2Dlodoffset(s, coords, offset) tex2Dlod(s, coords, offset)\n"
                         "#define tex2Dgather(s, t, c) tex2Dgather##c(s, t)\n"
                         "#define tex2Dgatheroffset(s, t, o, c) tex2Dgather##c(s, t, o)\n"
                         "#define tex2Dgather0 tex2DgatherR\n"
                         "#define tex2Dgather1 tex2DgatherG\n"
                         "#define tex2Dgather2 tex2DgatherB\n"
                         "#define tex2Dgather3 tex2DgatherA\n");
        set_open_policy(&policy);
        const bool preprocessed = pp.append_file(file);
        set_open_policy(nullptr);
        out.log += policy.errors + pp.errors();
        for (const auto& path : policy.opened)
            if (path != file) out.dependencies.push_back(path);
        if (!preprocessed) {
            if (out.log.empty()) out.log = "error: preprocessing failed\n";
            return finish();
        }
        source = pp.output();
    }
    if (source.size() > request.limits.preprocessed_bytes) {
        out.log += "error: preprocessed source is too large\n";
        return finish();
    }
    if (!nesting_ok(source, request.limits.nesting)) {
        out.log += "error: expressions or blocks are nested too deeply\n";
        return finish();
    }

    reshadefx::parser parser;
    parser.set_codegen_spirv(true, true, false);
    const bool parsed = parser.parse(std::move(source));
    out.log += parser.errors();
    const std::unique_ptr<reshadefx::codegen> codegen{parser.output_release()};
    if (!parsed || !codegen) {
        if (out.log.empty()) out.log = "error: compilation failed\n";
        return finish();
    }
    out.module = codegen->module();
    if (out.module.techniques.empty()) {
        out.log += "error: the effect defines no technique\n";
        return finish();
    }
    if (!check_limits(out, request)) return finish();

    for (const auto& [name, type] : out.module.entry_points) {
        std::string code, assembly;
        if (!codegen->assemble_code_for_entry_point(name, code, assembly, out.log) || code.size() < 20 || code.size() % 4) {
            out.log += "error: " + name + ": code generation failed\n";
            return finish();
        }
        std::vector<std::uint32_t> words(code.size() / 4);
        std::memcpy(words.data(), code.data(), code.size());
        out.spirv.emplace(name, std::move(words));
    }
    out.ok = true;
    return finish();
}

} // namespace sage2::render::fx
