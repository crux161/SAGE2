// SPDX-License-Identifier: MPL-2.0
#include "scene_file.hpp"
#include <array>
#include <charconv>
#include <cmath>
#include <span>

namespace sage2::project {
namespace {
// Shortest text that reads back as the same number, whatever the system's language settings.
template <typename T> void number(std::string& out, T value) {
    std::array<char, 40> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), value).ptr;
    out += ' ';
    out.append(text.data(), end);
}
void guid(std::string& out, std::uint64_t value) {
    std::array<char, 20> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), value, 16).ptr;
    out += ' ';
    out.append(text.data(), end);
}
// One word per name: '%', spaces and control characters become %XX.
void word(std::string& out, std::string_view text) {
    static constexpr char hex[] = "0123456789ABCDEF";
    out += ' ';
    if (text.empty()) out += "%00";
    for (const char c : text) {
        const auto b = static_cast<unsigned char>(c);
        if (b > 0x20 && b != 0x7f && b != '%') out += c;
        else { out += '%'; out += hex[b >> 4]; out += hex[b & 15]; }
    }
}
std::array<float*, 16> fields(Sage2MaterialParams& m) {
    return {&m.base_color[0], &m.base_color[1], &m.base_color[2], &m.base_color[3], &m.emission[0], &m.emission[1], &m.emission[2], &m.emission[3],
            &m.absorption[0], &m.absorption[1], &m.absorption[2], &m.absorption[3], &m.metallic, &m.roughness, &m.ior, nullptr};
}
std::array<float*, 11> fields(Sage2Camera& c) {
    return {&c.position.x, &c.position.y, &c.position.z, &c.yaw_deg, &c.pitch_deg, &c.fov_y_deg, &c.near_plane, &c.far_plane,
            &c.focal_length_mm, &c.aperture_fstop, &c.focus_distance_m};
}

class Line {
public:
    explicit Line(std::string_view text) : rest_{text} {}
    std::string_view next() {
        rest_.remove_prefix(std::min(rest_.find_first_not_of(' '), rest_.size()));
        const auto part = rest_.substr(0, rest_.find(' '));
        rest_.remove_prefix(part.size());
        return part;
    }
    template <typename T> bool number(T& out) {
        const auto part = next();
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), out);
        if (part.empty() || error != std::errc{} || end != part.data() + part.size()) return false;
        if constexpr (std::is_floating_point_v<T>) return std::isfinite(out);
        return true;
    }
    bool guid(std::uint64_t& out) {
        const auto part = next();
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), out, 16);
        return !part.empty() && error == std::errc{} && end == part.data() + part.size();
    }
    bool word(std::string& out) {
        const auto part = next();
        out.clear();
        if (part == "%00") return true;
        for (std::size_t i = 0; i < part.size(); ++i) {
            if (part[i] != '%') { out += part[i]; continue; }
            unsigned value{};
            if (part.size() - i < 3) return false;
            const auto [end, error] = std::from_chars(part.data() + i + 1, part.data() + i + 3, value, 16);
            if (error != std::errc{} || end != part.data() + i + 3) return false;
            out += static_cast<char>(value);
            i += 2;
        }
        return !part.empty();
    }
    bool done() { return next().empty(); }
private:
    std::string_view rest_;
};
bool read_entity(Line& line, SceneEntity& e) {
    auto& t = e.transform;
    bool good = line.word(e.name) && line.number(t.position.x) && line.number(t.position.y) && line.number(t.position.z);
    for (float* f : {&t.rotation.x, &t.rotation.y, &t.rotation.z, &t.rotation.w, &t.scale.x, &t.scale.y, &t.scale.z}) good = good && line.number(*f);
    return good && line.guid(e.mesh) && line.guid(e.material);
}
} // namespace

std::string write_scene(const SceneFile& scene) {
    std::string out = "SAGE2SCENE 3\n";
    if (scene.camera) {
        auto camera = *scene.camera;
        out += "CAMERA";
        for (const float* f : fields(camera)) number(out, *f);
        out += '\n';
    }
    for (const auto& b : scene.bundles) { out += "BUNDLE "; out += b; out += '\n'; }
    for (const auto& e : scene.entities) {
        const auto& t = e.transform;
        out += "ENTITY";
        word(out, e.name);
        for (const double d : {t.position.x, t.position.y, t.position.z}) number(out, d);
        for (const float f : {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w, t.scale.x, t.scale.y, t.scale.z}) number(out, f);
        guid(out, e.mesh);
        guid(out, e.material);
        out += '\n';
    }
    for (auto [id, params] : scene.materials) {
        out += "MATERIAL";
        guid(out, id);
        for (const float* f : fields(params)) if (f) number(out, *f);
        number(out, params.flags);
        out += '\n';
    }
    for (const auto& p : scene.properties) {
        out += "SCRIPT_PROP";
        word(out, p.type);
        word(out, p.property);
        number(out, p.value);
        out += '\n';
    }
    return out;
}

std::expected<SceneFile, std::string> read_scene(std::string_view text) {
    if (text.size() > kMaxSceneBytes) return std::unexpected("the scene file is too large");
    SceneFile scene;
    std::size_t row = 0;
    const auto fail = [&](std::string_view why) { return std::unexpected("line " + std::to_string(row) + ": " + std::string{why}); };
    while (!text.empty()) {
        ++row;
        const auto end = text.find('\n');
        auto content = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (content.ends_with('\r')) content.remove_suffix(1);
        Line line{content};
        const auto tag = line.next();
        if (row == 1) {
            int version{};
            if (tag != "SAGE2SCENE" || !line.number(version) || !line.done()) return fail("not a SAGE2 scene");
            if (version != 3) return fail("scene version " + std::to_string(version) + " is not supported here");
            continue;
        }
        if (tag.empty()) { if (!line.done()) return fail("damaged"); continue; }
        bool good = true;
        if (tag == "CAMERA") {
            Sage2Camera camera{};
            for (float* f : fields(camera)) good = good && line.number(*f);
            scene.camera = camera;
        } else if (tag == "ENTITY") {
            if (scene.entities.size() == kMaxSceneEntities) return fail("too many entities");
            good = read_entity(line, scene.entities.emplace_back());
        } else if (tag == "MATERIAL") {
            auto& [id, params] = scene.materials.emplace_back();
            good = line.guid(id);
            for (float* f : fields(params)) if (f) good = good && line.number(*f);
            good = good && line.number(params.flags);
        } else if (tag == "SCRIPT_PROP") {
            auto& p = scene.properties.emplace_back();
            good = line.word(p.type) && line.word(p.property) && line.number(p.value);
        } else if (tag == "BUNDLE") {
            good = !scene.bundles.emplace_back(line.next()).empty();
        } else return fail("unknown entry '" + std::string{tag.substr(0, 32)} + "'");
        if (!good || !line.done()) return fail("damaged " + std::string{tag} + " entry");
    }
    if (row == 0) { row = 1; return fail("not a SAGE2 scene"); }
    return scene;
}
} // namespace sage2::project
