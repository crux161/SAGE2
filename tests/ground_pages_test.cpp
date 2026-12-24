// SPDX-License-Identifier: Apache-2.0
// Page bookkeeping of the ground's virtual texture, without a GPU.
#include "render/ground_pages.hpp"
#include <cstdio>
#include <set>
#include <vector>

using namespace sage2::render;
using Page = GroundPages::Page;
namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

std::vector<std::uint32_t> marks(GroundPages::kEntries);
const auto any = [](const Page& p) { return GroundPages::surface_level(p.level); };
void want(GroundPages& g, std::initializer_list<Page> pages) { for (const auto& p : pages) marks[GroundPages::entry(p)] = 1; g.read(marks); }
bool same(const Page& a, const Page& b) { return a.level == b.level && a.x == b.x && a.z == b.z; }

// Every table entry names a slot of its own.
void consistent(const GroundPages& g) {
    std::set<std::uint32_t> slots;
    for (const auto e : g.table()) if (e) CHECK(e <= GroundPages::kSlots && slots.insert(e).second);
    CHECK(slots.size() == g.resident());
}

void basics() {
    GroundPages g;
    g.move(-3.5, 1000.25);
    want(g, {{0, -4, 1000}, {3, -1, 125}});
    CHECK(marks[GroundPages::entry({0, -4, 1000})] == 0); // taken in and cleared
    auto work = g.plan(any);
    CHECK(work.size() == 2 && same(work[0].page, {3, -1, 125}) && same(work[1].page, {0, -4, 1000})); // coarse first, negative places intact
    CHECK(g.plan(any).empty() && g.resident() == 2);
    consistent(g);
    // A page waits for the ground beneath it.
    want(g, {{8, -1, 3}});
    CHECK(g.plan([](const Page&) { return GroundPages::kNoSource; }).empty());
    CHECK(g.plan(any).size() == 1);
    // A frame that was never submitted has made nothing.
    g.cancel();
    CHECK(g.resident() == 2 && g.plan(any).size() == 1 && g.composed() == 3);
}

void moving() {
    GroundPages g;
    g.move(0.5, 0.5);
    want(g, {{0, 0, 0}, {0, 10, 0}, {5, 0, 0}});
    CHECK(g.plan(any).size() == 3);
    g.move(20.5, 0.5); // x = 0 leaves the window of level 0, whose entry then stands for x = 32
    CHECK(g.resident() == 2 && g.table()[GroundPages::entry({0, 0, 0})] == 0 && g.table()[GroundPages::entry({0, 10, 0})] != 0);
    CHECK(g.plan(any).empty()); // and the old wish does not carry over to the new place
    want(g, {{0, 32, 0}});
    const auto work = g.plan(any);
    CHECK(work.size() == 1 && same(work[0].page, {0, 32, 0}));
    g.move(1e6, -1e6);
    CHECK(g.resident() == 0);
    consistent(g);
}

void changes() {
    GroundPages g;
    g.move(100, 100);
    want(g, {{0, 100, 100}, {0, 110, 100}, {6, 1, 1}});
    CHECK(g.plan(any).size() == 3);
    g.surface_changed(0, 64, 64, 40); // reaches x = 104: the first page only; level 6 is made from coarser ground
    auto work = g.plan(any);
    CHECK(work.size() == 1 && same(work[0].page, {0, 100, 100}) && g.resident() == 3);
    g.surface_changed(2, 0, 0, 1024); // nothing here was made from anything that coarse
    CHECK(g.plan(any).empty());
    // Made from a stand-in, a page is made again when better ground arrives.
    want(g, {{0, 105, 100}});
    CHECK(g.plan([](const Page&) { return 1u; }).size() == 1);
    g.surface_changed(0, 64, 64, 64);
    CHECK(g.plan(any).size() == 3);
}

void crowded() {
    GroundPages g;
    g.move(0, 0);
    const auto look = [&](std::int32_t from, std::int32_t to) { for (std::int32_t z = -14; z < 14; ++z) for (std::int32_t x = from; x < to; ++x) marks[GroundPages::entry({4, x, z})] = 1; g.read(marks); };
    CHECK(g.bias() == GroundPages::kSharpest);
    look(-14, 14); // 784 pages, more than there is room for
    std::size_t made = 0;
    for (int i = 0; i < 40; ++i) { const auto n = g.plan(any).size(); CHECK(n <= GroundPages::kBudget); made += n; look(-14, 14); }
    CHECK(made == GroundPages::kSlots && g.resident() == GroundPages::kSlots && g.waiting() == 784 - GroundPages::kSlots); // no page in view is thrown out for another
    g.surface_changed(0, -224, -224, 448); // new ground shows even while there is no room
    CHECK(g.plan(any).size() == GroundPages::kBudget && g.resident() == GroundPages::kSlots);
    for (int i = 0; i < 400; ++i) { (void)g.plan(any); look(-14, 14); }
    CHECK(g.plan(any).empty());
    CHECK(g.bias() == GroundPages::kSoftest);
    // Look elsewhere: pages that nobody has asked for in a while make room, and detail returns.
    for (int i = 0; i < 1000; ++i) { (void)g.plan(any); for (std::int32_t z = -14; z < 14; ++z) marks[GroundPages::entry({2, z, 0})] = 1; g.read(marks); }
    for (std::int32_t z = -14; z < 14; ++z) CHECK(g.table()[GroundPages::entry({2, z, 0})] != 0);
    CHECK(g.waiting() == 0 && g.bias() == GroundPages::kSharpest);
    consistent(g);
}
} // namespace

int main() {
    basics(); moving(); changes(); crowded();
    if (!failures) std::puts("ground pages: ok");
    return failures ? 1 : 0;
}
