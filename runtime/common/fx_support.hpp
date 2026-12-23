// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "window_support.hpp"
namespace sage2::window {

inline Sage2StringView fx_view(const std::string& s) { return {s.data(), static_cast<std::uint32_t>(s.size()), 0}; }
inline std::string fx_log(const Session& s, Sage2FxEffect effect = SAGE2_FX_INVALID_EFFECT) {
    std::uint32_t length = 0;
    s.check(s.fx.log(s.engine, effect, nullptr, 0, &length), "fx log");
    std::string text(length, '\0');
    if (length) s.check(s.fx.log(s.engine, effect, text.data(), length, &length), "fx log");
    return text;
}
inline std::vector<Sage2FxTechniqueInfo> fx_techniques(const Session& s) {
    std::uint32_t count = 0;
    s.check(s.fx.techniques(s.engine, nullptr, 0, &count), "fx techniques");
    std::vector<Sage2FxTechniqueInfo> out(count);
    if (count) s.check(s.fx.techniques(s.engine, out.data(), count, &count), "fx techniques");
    return out;
}

// --fx FILE[,FILE...]: loads effects in this order and switches all their techniques on. A name
// that is not a file is looked up among the bundled effects; an .ini applies as a preset last.
inline void enable_fx(const Session& s, const std::string& list) {
    namespace fs = std::filesystem;
    const fs::path bundled{SAGE2_FX_DIR};
    std::error_code ec;
    if (fs::is_directory(bundled, ec)) s.check(s.fx.add_search_path(s.engine, fx_view(bundled.string())), "fx search path");
    std::vector<std::string> presets;
    for (std::size_t at = 0; at <= list.size();) {
        const auto end = std::min(list.find(',', at), list.size());
        const auto item = list.substr(at, end - at);
        at = end + 1;
        if (item.empty()) continue;
        fs::path file{item};
        if (file.extension() == ".ini") { presets.push_back(item); continue; }
        if (!fs::is_regular_file(file, ec)) file = bundled / (file.extension() == ".fx" ? item : item + ".fx");
        Sage2FxEffect effect{};
        const auto status = s.fx.load(s.engine, fx_view(file.string()), &effect);
        if (status == SAGE2_ERROR_ALREADY_EXISTS) continue;
        if (status != SAGE2_OK) throw std::runtime_error("effect " + item + " (status " + std::to_string(status) + ")\n" + fx_log(s));
        for (const auto& t : fx_techniques(s))
            if (t.effect == effect) s.check(s.fx.technique_enable(s.engine, effect, fx_view(t.name), 1u), "enable technique");
    }
    for (const auto& preset : presets)
        if (s.fx.preset_load(s.engine, fx_view(preset)) != SAGE2_OK) throw std::runtime_error("preset " + preset + ": " + fx_log(s));
    for (const auto& t : fx_techniques(s)) std::printf("FX %s%s\n", t.name, t.enabled ? "" : " (off)");
}
}
