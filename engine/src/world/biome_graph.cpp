// SPDX-License-Identifier: Apache-2.0
#include "biome_graph.hpp"
#include "erosion.hpp"
#include "noise.hpp"
#include "../render/color_lut.hpp"
#include "sage2_world_biomes.hpp"
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <tuple>

namespace sage2::world {
namespace {
enum Code : std::uint16_t {
    kInput, kConstant, kAdd, kSub, kMul, kDiv, kNeg, kLess, kLessEqual,
    kMin, kMax, kAbs, kSqrt, kExp, kSin, kCos, kFloor, kPow, kHypot, kClamp, kSmooth, kMix, kSelect, kRound32,
    kNoise, kFbm, kRidged, kRoute, kMoisture, kCover,
    kSkipUnless, kSkipIf // program code only: zero register `to` and skip `salt` operations if no point has (every point has) a > 0.5
};
struct Builtin { const char* name; Code code; int arguments; int fixed; }; // the last `fixed` arguments are whole constants
constexpr Builtin kBuiltins[] = {
    {"min", kMin, 2, 0}, {"max", kMax, 2, 0}, {"abs", kAbs, 1, 0}, {"sqrt", kSqrt, 1, 0}, {"exp", kExp, 1, 0}, {"sin", kSin, 1, 0}, {"cos", kCos, 1, 0},
    {"floor", kFloor, 1, 0}, {"pow", kPow, 2, 0}, {"hypot", kHypot, 2, 0}, {"clamp", kClamp, 3, 0}, {"smooth", kSmooth, 3, 0}, {"mix", kMix, 3, 0},
    {"select", kSelect, 3, 0}, {"round32", kRound32, 1, 0}, {"noise", kNoise, 3, 1}, {"fbm", kFbm, 4, 2}, {"ridged", kRidged, 4, 2},
    {"route_z", kRoute, 1, 0}, {"ground_moisture", kMoisture, 2, 0}, {"stand_cover", kCover, 3, 0}};

double apply(std::uint16_t code, double a, double b, double c, std::uint32_t salt, std::uint32_t seed) noexcept {
    switch (code) {
    case kAdd: return a + b; case kSub: return a - b; case kMul: return a * b; case kDiv: return a / b; case kNeg: return -a;
    case kLess: return a < b ? 1.0 : 0.0; case kLessEqual: return a <= b ? 1.0 : 0.0;
    case kMin: return std::min(a, b); case kMax: return std::max(a, b); case kAbs: return std::abs(a);
    case kSqrt: return std::sqrt(a); case kExp: return std::exp(a); case kSin: return std::sin(a); case kCos: return std::cos(a);
    case kFloor: return std::floor(a); case kPow: return std::pow(a, b); case kHypot: return std::hypot(a, b);
    case kClamp: return std::min(std::max(a, b), c); case kSmooth: return noise::smooth(a, b, c); case kMix: return noise::lerp(a, b, c);
    case kSelect: return a > 0.5 ? b : c; case kRound32: return static_cast<double>(static_cast<float>(a));
    // A lattice coordinate has to fit an integer, whatever the file asks for.
    case kNoise: return std::abs(a) < 1e9 && std::abs(b) < 1e9 ? noise::noise2(a, b, seed + salt) : 0.0;
    case kFbm: return std::abs(a) < 1e6 && std::abs(b) < 1e6 ? noise::fbm(a, b, static_cast<int>(c), seed + salt) : 0.0;
    case kRidged: return std::abs(a) < 1e6 && std::abs(b) < 1e6 ? noise::ridged(a, b, static_cast<int>(c), seed + salt) : 0.0;
    case kRoute: return noise::route_z(a); case kMoisture: return ground_moisture(a, b); case kCover: return stand_cover(a, b, c);
    default: return 0.0;
    }
}
} // namespace

#if defined(_MSC_VER)
#define SAGE2_RESTRICT __restrict
#else
#define SAGE2_RESTRICT __restrict__
#endif
void BiomeProgram::run(const Lane* in, Lane* out, std::size_t n, std::uint32_t seed) const noexcept {
    Lane work[kWork]; // written before it is read: that is what the compiler checked
    const std::size_t constants = inputs_, first = inputs_ + constants_.size();
    const auto at = [&](std::uint16_t i) { return i >= first ? work[i - first].data() : i >= constants ? constants_[i - constants].data() : in[i].data(); };
    for (std::size_t k = 0; k < ops_.size(); ++k) {
        const Op& op = ops_[k];
        double* SAGE2_RESTRICT to = work[op.to].data(); // never one of the operands
        const double *a = at(op.a), *b = at(op.b), *c = at(op.c);
        const auto each = [&](auto&& f) { for (std::size_t i = 0; i < n; ++i) to[i] = f(i); };
        switch (op.code) { // the common ones as loops of their own, so that they vectorize
        case kAdd: each([&](std::size_t i) { return a[i] + b[i]; }); break;
        case kSub: each([&](std::size_t i) { return a[i] - b[i]; }); break;
        case kMul: each([&](std::size_t i) { return a[i] * b[i]; }); break;
        case kDiv: each([&](std::size_t i) { return a[i] / b[i]; }); break;
        case kMin: each([&](std::size_t i) { return b[i] < a[i] ? b[i] : a[i]; }); break;
        case kMax: each([&](std::size_t i) { return a[i] < b[i] ? b[i] : a[i]; }); break;
        case kSmooth: each([&](std::size_t i) { return noise::smooth(a[i], b[i], c[i]); }); break;
        case kMix: each([&](std::size_t i) { return noise::lerp(a[i], b[i], c[i]); }); break;
        case kSelect: each([&](std::size_t i) { return a[i] > 0.5 ? b[i] : c[i]; }); break;
        case kSkipUnless: case kSkipIf: {
            const auto taken = static_cast<std::size_t>(std::count_if(a, a + n, [](double v) { return v > 0.5; }));
            if (taken != (op.code == kSkipIf ? n : 0)) break;
            std::fill_n(to, n, 0.0);
            k += op.salt;
            break;
        }
        default: each([&](std::size_t i) { return apply(op.code, a[i], b[i], c[i], op.salt, seed); });
        }
    }
    for (std::size_t i = 0; i < outputs_.size(); ++i) std::copy_n(at(outputs_[i]), n, out[i].begin());
}

// One pass over the text. Expressions become a graph of unique nodes, so a value used twice is
// computed once; a program is the part of that graph its outputs can reach.
class BiomeCompiler {
public:
    explicit BiomeCompiler(std::string_view text) : text_{text}, constants_{{"city_x", noise::kCityX}, {"city_z", noise::kCityZ}} {}
    std::shared_ptr<const BiomeGraph> run(std::string& error) {
        auto g = std::make_shared<BiomeGraph>();
        g->text = std::string{text_};
        next();
        std::array<bool, SAGE2_BIOME_COUNT> seen{};
        std::array<bool, 6> graphs{};
        while (!failed() && token_ != End) {
            if (accept("const")) { constant(); continue; }
            if (accept("fn")) { function(); continue; }
            if (accept("biome")) {
                const auto name = identifier();
                std::size_t b = 0;
                while (b < seen.size() && name != kBiomeNames[b]) ++b;
                if (b == seen.size() || seen[b]) { fail(b == seen.size() ? "there is no biome '" + name + "'" : "biome '" + name + "' is described twice"); break; }
                seen[b] = true;
                biome(*g, b);
                continue;
            }
            if (accept("graph")) {
                const auto name = identifier();
                static constexpr const char* kLand[] = {"x", "z", "height", "coast", "forest", "mountain", "city", "islands"};
                static constexpr const char* kSurface[] = {"x", "z", "height", "coast", "forest", "mountain", "city", "islands", "flow", "soil", "curvature", "road", "bridge", "river", "water", "grain", "eroded"};
                static constexpr const char* kPlace[] = {"x", "z", "height", "coast", "forest", "mountain", "city", "islands", "sand", "grass", "litter", "rock", "snow", "paved", "dirt", "wet",
                                                         "needles", "moss", "mud", "scree", "soil", "moisture", "cover", "road", "river", "water", "grain", "slope", "light"};
                static_assert(std::size(kLand) == BiomeGraph::kLandIn && std::size(kSurface) == BiomeGraph::kSurfaceIn && std::size(kPlace) == BiomeGraph::kPlaceIn);
                const std::array<const char*, 6> names{"land", "weathering", "surface", "growth", "scatter", "city"};
                std::size_t k = 0;
                while (k < names.size() && name != names[k]) ++k;
                if (k == names.size() || graphs[k]) { fail(k == names.size() ? "there is no graph '" + name + "'" : "graph '" + name + "' is described twice"); break; }
                graphs[k] = true;
                if (k == 0) program(&g->land, kLand, {"height"});
                else if (k == 1) program(&g->weathering, kLand, {"erosion", "fertility"});
                else if (k == 2) program(&g->surface, kSurface, {"sand", "grass", "litter", "rock", "snow", "paved", "dirt", "wet", "needles", "moss", "mud", "scree", "moisture", "cover"});
                else if (k == 3) program(&g->growth, kPlace, {"wind", "pine", "broadleaf", "cedar", "maple", "shrub"});
                else if (k == 5) { static constexpr const char* kIn[] = {"x", "z"}; program(&g->city, kIn, {"level"}); }
                else program(g->scatter.data(), kPlace, {"boulders", "logs", "stones", "tussocks", "dryness"}, true);
                continue;
            }
            if (accept("border")) {
                if (has_along_) { fail("the border graph is described twice"); break; }
                has_along_ = true;
                static constexpr const char* kBorder[] = {"x", "z"};
                program(&g->along, kBorder, {"along"});
                continue;
            }
            if (accept("river")) { river(*g); continue; }
            fail("expected const, fn, border, river, biome or graph");
        }
        if (!failed()) {
            for (std::size_t b = 0; b < seen.size(); ++b) if (!seen[b]) { fail(std::string{"biome '"} + kBiomeNames[b] + "' is missing"); break; }
            if (!has_along_ || !std::all_of(graphs.begin(), graphs.end(), [](bool v) { return v; })) fail("a graph is missing: border, land, city, weathering, surface, growth and scatter are all needed");
            for (std::size_t b = 0; b + 1 < g->border.size(); ++b) if (!(g->border[b] < g->border[b + 1])) fail("borders must run from west to east");
        }
        error = error_;
        if (failed()) return nullptr;
        return g;
    }

private:
    static constexpr std::size_t kMaxNodes = 4096;
    enum Token { End, Name, Number, Symbol };
    struct Node { std::uint16_t code; std::uint16_t a, b, c; std::uint32_t salt; double value; };
    struct Function { std::vector<std::string> parameters; std::size_t at; int line; };
    using Scope = std::map<std::string, std::uint16_t, std::less<>>;

    // ---- Text
    bool failed() const { return !error_.empty(); }
    void fail(std::string what) {
        if (!failed()) error_ = "line " + std::to_string(caller_ ? caller_ : line_) + ": " + std::move(what);
        token_ = End; word_ = {};
    }
    void next() {
        if (failed()) return;
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (c == '\n') { ++line_; ++at_; }
            else if (c == ' ' || c == '\t' || c == '\r') ++at_;
            else if (c == '#') while (at_ < text_.size() && text_[at_] != '\n') ++at_;
            else break;
        }
        if (at_ == text_.size()) { token_ = End; word_ = {}; return; }
        const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
        const auto digit = [](char c) { return c >= '0' && c <= '9'; };
        const char c = text_[at_];
        const std::size_t from = at_;
        if (letter(c)) {
            while (at_ < text_.size() && (letter(text_[at_]) || digit(text_[at_]))) ++at_;
            token_ = Name; word_ = text_.substr(from, at_ - from);
        } else if (digit(c) || c == '.') {
            // strtod semantics without the locale; every double the file can name is read exactly.
            const auto r = std::from_chars(text_.data() + at_, text_.data() + text_.size(), number_);
            if (r.ec != std::errc{} || !std::isfinite(number_)) { fail("not a number"); return; }
            at_ = static_cast<std::size_t>(r.ptr - text_.data());
            token_ = Number; word_ = text_.substr(from, at_ - from);
        } else {
            at_ += (c == '<' && at_ + 1 < text_.size() && text_[at_ + 1] == '=') || (c == '>' && at_ + 1 < text_.size() && text_[at_ + 1] == '=') ? 2 : 1;
            token_ = Symbol; word_ = text_.substr(from, at_ - from);
        }
    }
    bool is(std::string_view w) const { return token_ != End && token_ != Number && word_ == w; }
    bool accept(std::string_view w) { if (!is(w)) return false; next(); return true; }
    void expect(std::string_view w) { if (!accept(w)) fail("expected '" + std::string{w} + "'" + (token_ == End ? std::string{} : " before '" + std::string{word_} + "'")); }
    std::string identifier() { if (token_ != Name) { fail("expected a name"); return {}; } std::string n{word_}; next(); return n; }

    // ---- Graph
    std::uint16_t node(std::uint16_t code, std::uint16_t a = 0, std::uint16_t b = 0, std::uint16_t c = 0, std::uint32_t salt = 0, double value = 0) {
        if (failed()) { if (nodes_.empty()) nodes_.push_back({}); return 0; } // register 0 always exists
        const int count = arity(code);
        if (count && nodes_[a].code == kConstant && (count < 2 || nodes_[b].code == kConstant) && (count < 3 || nodes_[c].code == kConstant) &&
            code != kNoise && code != kFbm && code != kRidged)
            return node(kConstant, 0, 0, 0, 0, apply(code, nodes_[a].value, nodes_[b].value, nodes_[c].value, 0, 0));
        std::uint64_t bits;
        std::memcpy(&bits, &value, 8);
        const auto key = std::make_tuple(code, a, b, c, salt, bits);
        if (const auto it = unique_.find(key); it != unique_.end()) return it->second;
        if (nodes_.size() >= kMaxNodes) { fail("too much in one graph"); return 0; }
        nodes_.push_back({code, a, b, c, salt, value});
        const auto id = static_cast<std::uint16_t>(nodes_.size() - 1);
        unique_.emplace(key, id);
        return id;
    }
    std::uint16_t number(double v) { return node(kConstant, 0, 0, 0, 0, v); }
    std::uint16_t factor(const Scope& scope) {
        if (++depth_ > 64) { fail("nested too deeply"); return 0; }
        struct Leave { int& d; ~Leave() { --d; } } leave{depth_};
        if (token_ == Number) { const double v = number_; next(); return number(v); }
        if (accept("-")) { const auto a = factor(scope); return node(kNeg, a); }
        if (accept("(")) { const auto a = expression(scope); expect(")"); return a; }
        if (token_ != Name) { fail("expected a value"); return 0; }
        const std::string name = identifier();
        if (!is("(")) {
            if (const auto it = scope.find(name); it != scope.end()) return it->second;
            if (const auto it = constants_.find(name); it != constants_.end()) return number(it->second);
            fail("unknown name '" + name + "'"); return 0;
        }
        next();
        std::vector<std::uint16_t> args;
        if (!is(")")) do args.push_back(expression(scope)); while (!failed() && args.size() < 32 && accept(","));
        expect(")");
        if (failed()) return 0;
        for (const auto& f : kBuiltins) {
            if (name != f.name) continue;
            // min and max take any number of values, from left to right.
            if ((f.code == kMin || f.code == kMax) && args.size() > 2) { auto v = args[0]; for (std::size_t i = 1; i < args.size(); ++i) v = node(f.code, v, args[i]); return v; }
            if (args.size() != static_cast<std::size_t>(f.arguments)) { fail(name + "() takes " + std::to_string(f.arguments) + " values"); return 0; }
            if (!f.fixed) return node(f.code, args[0], f.arguments > 1 ? args[1] : std::uint16_t{0}, f.arguments > 2 ? args[2] : std::uint16_t{0});
            const auto whole = [&](std::size_t i, double lo, double hi) {
                const auto& n = nodes_[args[i]];
                if (n.code != kConstant || n.value != std::floor(n.value) || n.value < lo || n.value > hi) { fail(name + "() needs a whole constant from " + std::to_string(static_cast<int>(lo)) + " to " + std::to_string(static_cast<int>(hi)) + " there"); return 0.0; }
                return n.value;
            };
            if (f.code == kNoise) return node(kNoise, args[0], args[1], 0, static_cast<std::uint32_t>(whole(2, 0, 99999)));
            (void)whole(2, 1, 10);
            return node(f.code, args[0], args[1], args[2], static_cast<std::uint32_t>(whole(3, 0, 99999)));
        }
        const auto f = functions_.find(name);
        if (f == functions_.end()) { fail("unknown function '" + name + "'"); return 0; }
        if (args.size() != f->second.parameters.size()) { fail(name + "() takes " + std::to_string(f->second.parameters.size()) + " values"); return 0; }
        // Functions are expanded where they are used. A body can only use functions above it, so this ends.
        Scope inner;
        for (std::size_t i = 0; i < args.size(); ++i) inner.emplace(f->second.parameters[i], args[i]);
        if (++expanded_ > 4096) { fail("too many function calls"); return 0; }
        const auto back = std::make_tuple(at_, line_, token_, word_, number_);
        const bool outermost = !caller_;
        if (outermost) caller_ = line_; // the body was fine when it was defined: what is wrong now is this use of it
        at_ = f->second.at; line_ = f->second.line;
        next();
        const auto v = expression(inner);
        if (failed()) return 0;
        std::tie(at_, line_, token_, word_, number_) = back;
        if (outermost) caller_ = 0;
        return v;
    }
    std::uint16_t term(const Scope& scope) {
        auto a = factor(scope);
        for (;;) {
            if (accept("*")) { const auto b = factor(scope); a = node(kMul, a, b); }
            else if (accept("/")) { const auto b = factor(scope); a = node(kDiv, a, b); }
            else return a;
        }
    }
    std::uint16_t sum(const Scope& scope) {
        auto a = term(scope);
        for (;;) {
            if (accept("+")) { const auto b = term(scope); a = node(kAdd, a, b); }
            else if (accept("-")) { const auto b = term(scope); a = node(kSub, a, b); }
            else return a;
        }
    }
    std::uint16_t expression(const Scope& scope) {
        const auto a = sum(scope);
        if (accept("<")) return node(kLess, a, sum(scope));
        if (accept(">")) return node(kLess, sum(scope), a);
        if (accept("<=")) return node(kLessEqual, a, sum(scope));
        if (accept(">=")) return node(kLessEqual, sum(scope), a);
        return a;
    }
    void fresh() { nodes_.clear(); unique_.clear(); roots_.clear(); expanded_ = 0; }
    double constant_value() {
        fresh();
        const auto v = expression({});
        if (failed()) return 0;
        if (nodes_[v].code != kConstant || !std::isfinite(nodes_[v].value)) { fail("this has to be a constant"); return 0; }
        return nodes_[v].value;
    }
    void constant() {
        const auto name = identifier();
        expect("=");
        const double v = constant_value();
        if (!failed() && !constants_.emplace(name, v).second) fail("'" + name + "' is defined twice");
        expect(";");
    }
    void function() {
        const auto name = identifier();
        for (const auto& f : kBuiltins) if (name == f.name) { fail("'" + name + "' is built in"); return; }
        Function f;
        expect("(");
        if (!is(")")) do f.parameters.push_back(identifier()); while (!failed() && f.parameters.size() < 16 && accept(","));
        expect(")");
        if (!is("=")) { expect("="); return; }
        f.at = at_; f.line = line_;
        // Read it once now, with stand-in values, so that a mistake is reported at its own line.
        fresh();
        Scope scope;
        for (const auto& p : f.parameters) if (!scope.emplace(p, node(kInput, static_cast<std::uint16_t>(scope.size()))).second) { fail("'" + p + "' is named twice"); return; }
        next();
        (void)expression(scope);
        if (!failed() && !functions_.emplace(name, std::move(f)).second) fail("'" + name + "' is defined twice");
        expect(";");
    }
    // `each`: outputs.size() programs in a row, one for every output, instead of one for all.
    void program(BiomeProgram* out, std::span<const char* const> inputs, std::initializer_list<const char*> outputs, bool each = false) {
        fresh();
        Scope scope;
        for (std::size_t i = 0; i < inputs.size(); ++i) scope[inputs[i]] = node(kInput, static_cast<std::uint16_t>(i));
        std::map<std::string, bool, std::less<>> assigned;
        expect("{");
        while (!failed() && !is("}")) {
            const auto name = identifier();
            expect("=");
            const auto v = expression(scope);
            if (assigned[name]) fail("'" + name + "' is set twice");
            expect(";");
            assigned[name] = true;
            scope[name] = v;
        }
        expect("}");
        for (const char* o : outputs) if (!failed() && !assigned[o]) fail(std::string{"this graph has to set '"} + o + "'");
        if (failed()) return;
        for (const char* o : outputs) roots_.push_back(scope[o]);
        if (!each) *out = generate(roots_, inputs.size());
        else for (std::size_t i = 0; i < outputs.size(); ++i) out[i] = generate({&roots_[i], 1}, inputs.size());
        roots_.clear();
    }

    // ---- Code
    static int arity(std::uint16_t code) { // inputs and constants name no other node
        if (code <= kConstant) return 0;
        if (code == kNeg || code == kRound32 || code == kRoute || (code >= kAbs && code <= kFloor)) return 1;
        return code == kClamp || code == kSmooth || code == kMix || code == kSelect || code == kFbm || code == kRidged || code == kCover ? 3 : 2;
    }
    // Every node that `from` reaches, not counting what is behind operand `cut` (1 is b, 2 is c) of node `select`.
    std::vector<std::uint8_t> reach(std::span<const std::uint16_t> from, std::size_t select = SIZE_MAX, int cut = 0) const {
        std::vector<std::uint8_t> used(nodes_.size());
        for (const auto f : from) used[f] = 1;
        for (std::size_t i = nodes_.size(); i-- > 0;) { // operands come before their users
            if (!used[i]) continue;
            const auto& n = nodes_[i];
            const std::uint16_t operand[3]{n.a, n.b, n.c};
            for (int k = 0; k < arity(n.code); ++k) if (i != select || k != cut) used[operand[k]] = 1;
        }
        return used;
    }
    // Puts the nodes in order. What only one branch of a select() needs comes right before it, behind a skip.
    struct Step { std::uint16_t code, node; std::uint32_t skip; }; // a skip step names the select
    void order(std::uint16_t id, std::span<const std::uint16_t> roots, std::vector<std::uint8_t>& done, std::vector<Step>& steps) {
        const auto& n = nodes_[id];
        if (done[id] || n.code <= kConstant) return;
        const std::uint16_t operand[3]{n.a, n.b, n.c};
        if (n.code != kSelect) {
            for (int k = 0; k < arity(n.code); ++k) order(operand[k], roots, done, steps);
        } else {
            order(n.a, roots, done, steps);
            for (int branch = 1; branch < 3; ++branch) {
                const auto needed = reach({&operand[branch], 1}), elsewhere = reach(roots, id, branch);
                for (std::size_t i = 0; i < nodes_.size(); ++i) if (needed[i] && elsewhere[i]) order(static_cast<std::uint16_t>(i), roots, done, steps);
                if (done[operand[branch]] || nodes_[operand[branch]].code <= kConstant) continue;
                const std::size_t at = steps.size();
                steps.push_back({branch == 1 ? kSkipUnless : kSkipIf, id, 0});
                order(operand[branch], roots, done, steps);
                steps[at].skip = static_cast<std::uint32_t>(steps.size() - at - 1);
            }
        }
        done[id] = 1;
        steps.push_back({n.code, id, 0});
    }
    BiomeProgram generate(std::span<const std::uint16_t> roots, std::size_t inputs) {
        BiomeProgram out;
        if (failed()) return out;
        std::vector<std::uint8_t> done(nodes_.size());
        std::vector<Step> steps;
        for (const auto r : roots) order(r, roots, done, steps);
        const auto used = reach(roots);
        std::vector<std::uint16_t> at(nodes_.size());
        out.inputs_ = static_cast<std::uint32_t>(inputs);
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (nodes_[i].code == kInput) at[i] = nodes_[i].a;
            else if (nodes_[i].code == kConstant && used[i]) {
                at[i] = static_cast<std::uint16_t>(inputs + out.constants_.size());
                out.constants_.emplace_back().fill(nodes_[i].value);
            }
        }
        const auto first = static_cast<std::uint16_t>(inputs + out.constants_.size());
        // A register is free again after the last step that reads it. Skips read their condition, and the
        // select they belong to reads the branch's register, so no value is lost by jumping.
        std::vector<std::size_t> last(nodes_.size());
        for (std::size_t s = 0; s < steps.size(); ++s) {
            const auto& n = nodes_[steps[s].node];
            const std::uint16_t operand[3]{n.a, n.b, n.c};
            const int count = steps[s].code >= kSkipUnless ? 1 : arity(n.code);
            for (int k = 0; k < count; ++k) last[operand[k]] = s;
        }
        for (const auto r : roots) last[r] = SIZE_MAX;
        std::vector<std::uint16_t> unused;
        std::uint16_t high = 0;
        const auto take = [&] { if (unused.empty()) return high++; const auto r = unused.back(); unused.pop_back(); return r; };
        std::vector<std::uint8_t> placed(nodes_.size());
        for (std::size_t s = 0; s < steps.size(); ++s) {
            const auto& step = steps[s];
            const auto& n = nodes_[step.node];
            if (step.code >= kSkipUnless) { // the branch's value gets its register now, because the skip fills it
                const auto value = step.code == kSkipUnless ? n.b : n.c;
                const auto r = take();
                at[value] = static_cast<std::uint16_t>(first + r); placed[value] = 1;
                out.ops_.push_back({step.code, r, at[n.a], 0, 0, step.skip});
            } else {
                if (!placed[step.node]) { at[step.node] = static_cast<std::uint16_t>(first + take()); placed[step.node] = 1; }
                out.ops_.push_back({n.code, static_cast<std::uint16_t>(at[step.node] - first), at[n.a], at[n.b], at[n.c], n.salt});
            }
            const std::uint16_t operand[3]{n.a, n.b, n.c};
            for (int k = 0; k < 3; ++k) { // after the result has its place, so that no operation overwrites what it reads
                if (nodes_[operand[k]].code <= kConstant || last[operand[k]] != s || !placed[operand[k]]) continue;
                unused.push_back(static_cast<std::uint16_t>(at[operand[k]] - first));
                last[operand[k]] = SIZE_MAX;
            }
        }
        for (const auto r : roots) out.outputs_.push_back(at[r]);
        if (high > BiomeProgram::kWork) fail("too many values at once in one graph");
        return out;
    }
    void river(BiomeGraph& g) {
        if (!rivers_.emplace(identifier(), true).second) fail("this river is described twice");
        if (g.rivers.size() == 16) fail("a world has at most 16 rivers");
        RiverDesc r;
        expect("{");
        while (!failed() && !is("}")) {
            const auto name = identifier();
            const auto metres = [&](double& to, double least, double most) {
                if (to > 0) fail("this is set twice");
                expect("=");
                to = constant_value();
                if (!failed() && !(to >= least && to <= most)) fail("a river's " + name + " is " + std::to_string(static_cast<int>(least)) + " to " + std::to_string(static_cast<int>(most)) + " m");
                expect(";");
            };
            if (name == "width") metres(r.width, 4, 200);
            else if (name == "depth") metres(r.depth, 1, 50);
            else if (name == "banks") metres(r.banks, 8, 600);
            else if (name == "silt" || name == "algae") {
                double& to = name == "silt" ? r.silt : r.algae;
                if (to > 0) fail("this is set twice");
                expect("=");
                to = constant_value();
                if (!failed() && !(to >= 0 && to <= 1)) fail("a river's " + name + " is 0 to 1");
                expect(";");
            } else if (name == "point") {
                expect("=");
                const double x = constant_value(); expect(",");
                const double z = constant_value(); expect(",");
                const double bed = constant_value();
                if (!failed()) {
                    if (std::abs(x) > 2e4 || std::abs(z) > 2e4 || std::abs(bed) > 4000) fail("this point is outside the world");
                    else if (r.points.size() == 64) fail("a river has at most 64 points");
                    else if (!r.points.empty() && bed > r.points.back().bed) fail("a river cannot run uphill");
                    else if (!r.points.empty() && std::hypot(x - r.points.back().x, z - r.points.back().z) < 32.0) fail("points of a river are at least 32 m apart");
                    r.points.push_back({x, z, bed});
                }
                expect(";");
            } else if (!failed()) fail("a river has no '" + name + "'");
        }
        expect("}");
        if (!failed() && (r.width <= 0 || r.depth <= 0 || r.banks <= 0 || r.points.size() < 2)) fail("a river needs width, depth, banks and at least two points");
        g.rivers.push_back(std::move(r));
    }
    void values(float* to, std::size_t count) {
        for (std::size_t i = 0; i < count && !failed(); ++i) { if (i) expect(","); to[i] = static_cast<float>(constant_value()); }
    }
    void biome(BiomeGraph& g, std::size_t b) {
        const bool last = b + 1 == SAGE2_BIOME_COUNT;
        unsigned seen = 0;
        const auto once = [&](unsigned bit) { if (seen & bit) fail("this is set twice"); seen |= bit; };
        auto& l = g.look[b];
        expect("{");
        while (!failed() && !is("}")) {
            const auto name = identifier();
            float v[2]{};
            if (name == "until" && !last) { once(1); expect("="); g.border[b] = constant_value(); expect(";"); }
            else if (name == "blend" && !last) { once(2); expect("="); g.blend[b] = constant_value(); if (!failed() && !(g.blend[b] >= 1.0)) fail("a blend is at least 1 m"); expect(";"); }
            else if (name == "landform") { once(4); static constexpr const char* kIn[] = {"x", "z"}; program(&g.height[b], kIn, {"height"}); }
            else if (name == "grade") { once(1024); g.graded[b] = true; static constexpr const char* kIn[] = {"red", "green", "blue"}; program(&g.grade[b], kIn, {"red", "green", "blue"}); }
            else if (name == "rocks") {
                once(2048); expect("=");
                do {
                    const auto rock = identifier();
                    const auto k = std::find(std::begin(kRockNames), std::end(kRockNames), rock) - std::begin(kRockNames);
                    if (!failed() && k == static_cast<std::ptrdiff_t>(std::size(kRockNames))) fail("there is no rock '" + rock + "'");
                    if (!failed() && g.rocks[b].size() == 16) fail("a biome has at most 16 rocks");
                    g.rocks[b].push_back(static_cast<Rock>(k));
                } while (!failed() && accept(","));
                expect(";");
            }
            else if (name == "sun") { once(8); expect("="); float s[3]{}; values(s, 3); expect(";"); l.sun_elevation = s[0]; l.sun_azimuth = s[1]; l.sun_intensity = s[2]; }
            else if (name == "air") { once(16); expect("="); float s[3]{}; values(s, 3); expect(";"); l.rayleigh = s[0]; l.mie = s[1]; l.aerial = s[2]; }
            else if (name == "exposure") { once(32); expect("="); values(&l.exposure_ev, 1); expect(";"); }
            else if (name == "gain") { once(64); expect("="); values(l.gain, 3); expect(";"); }
            else if (name == "lift") { once(128); expect("="); values(l.lift, 3); expect(";"); }
            else if (name == "tone") { once(256); expect("="); values(v, 2); expect(";"); l.saturation = v[0]; l.contrast = v[1]; }
            else if (name == "fog") { once(512); expect("="); float s[3]{}; values(s, 3); l.fog_density = 1.0f / s[0]; l.fog_base = s[1]; l.fog_falloff = s[2]; if (!failed() && (!(s[0] >= 100.0f) || !(s[2] >= 1.0f))) fail("fog needs a range of at least 100 m and a falloff of at least 1 m"); expect(";"); }
            else if (!failed()) fail("a biome has no '" + name + "'");
        }
        expect("}");
        if (g.rocks[b].empty()) g.rocks[b] = {Rock::Strata, Rock::Boulder, Rock::Shard};
        if (!failed() && (seen & 1023u) != (last ? 1020u : 1023u)) fail(std::string{"biome '"} + kBiomeNames[b] + "' needs until, blend, landform, sun, air, exposure, gain, lift, tone and fog");
    }

    std::string_view text_, word_;
    std::string error_;
    std::size_t at_{};
    int line_{1}, caller_{}, depth_{}, expanded_{};
    Token token_{End};
    double number_{};
    bool has_along_{};
    std::map<std::string, bool, std::less<>> rivers_;
    std::map<std::string, double, std::less<>> constants_;
    std::map<std::string, Function, std::less<>> functions_;
    std::vector<Node> nodes_;
    std::vector<std::uint16_t> roots_;
    std::map<std::tuple<std::uint16_t, std::uint16_t, std::uint16_t, std::uint16_t, std::uint32_t, std::uint64_t>, std::uint16_t> unique_;
};

std::shared_ptr<const BiomeGraph> BiomeGraph::parse(std::string_view text, std::string& error) {
    if (text.size() > kBiomeTextMax) { error = "the file is larger than 256 KiB"; return nullptr; }
    return BiomeCompiler{text}.run(error);
}
const std::shared_ptr<const BiomeGraph>& BiomeGraph::standard() {
    static const std::shared_ptr<const BiomeGraph> graph = [] {
        std::string error;
        auto g = parse({reinterpret_cast<const char*>(world_biomes), sizeof world_biomes}, error);
        if (!g) { std::fprintf(stderr, "assets/world/default.s2biome: %s\n", error.c_str()); std::abort(); } // the build is broken, and tests/biome_graph_test.cpp says so
        return g;
    }();
    return graph;
}

BiomeLook blend_look(const std::array<float, SAGE2_BIOME_COUNT>& w, const BiomeGraph& graph) noexcept {
    BiomeLook out{};
    constexpr std::size_t n = sizeof(BiomeLook) / sizeof(float);
    float sum[n]{}, total = 1e-6f;
    for (std::uint32_t b = 0; b < SAGE2_BIOME_COUNT; ++b) {
        float v[n];
        std::memcpy(v, &graph.look[b], sizeof v);
        for (std::size_t i = 0; i < n; ++i) sum[i] += v[i] * w[b];
        total += w[b];
    }
    for (float& v : sum) v /= total;
    std::memcpy(&out, sum, sizeof out);
    return out;
}
void append_grade(std::vector<std::uint64_t>& out, const BiomeGraph& graph, std::uint32_t biome) {
    constexpr std::uint32_t size = render::ColorLut::kSize;
    static_assert(size % BiomeProgram::kLanes == 0);
    constexpr double step = 1.0 / (size - 1);
    BiomeProgram::Lane in[3], color[3];
    for (std::uint32_t b = 0; b < size; ++b) for (std::uint32_t g = 0; g < size; ++g) for (std::uint32_t r = 0; r < size; r += BiomeProgram::kLanes) {
        for (std::uint32_t i = 0; i < BiomeProgram::kLanes; ++i) { in[0][i] = (r + i) * step; in[1][i] = g * step; in[2][i] = b * step; }
        if (graph.graded[biome]) graph.grade[biome].run(in, color, BiomeProgram::kLanes, 0);
        else std::copy(std::begin(in), std::end(in), std::begin(color));
        for (std::uint32_t i = 0; i < BiomeProgram::kLanes; ++i) out.push_back(render::lut_texel({static_cast<float>(color[0][i]), static_cast<float>(color[1][i]), static_cast<float>(color[2][i])}));
    }
}
} // namespace sage2::world
