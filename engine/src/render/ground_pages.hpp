// SPDX-License-Identifier: Apache-2.0
// Bookkeeping of the ground's runtime virtual texture. The G-buffer pass marks the pages its pixels
// want; this decides which of them the GPU composites next and where they go. No Vulkan in here.
//
// Level l has texels of 2^(l-7) m and pages of 128 of them. Each level's page table is a window of
// 32 x 32 pages around the camera, addressed modulo 32, so moving the window moves no data.
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

namespace sage2::render {

class GroundPages {
public:
    static constexpr std::uint32_t kLevels = 9, kSide = 32, kTexels = 128, kBorder = 2;
    static constexpr std::uint32_t kAtlasPages = 24, kSlots = kAtlasPages * kAtlasPages, kAtlasTexels = kAtlasPages * (kTexels + 2 * kBorder);
    static constexpr std::uint32_t kEntries = kLevels * kSide * kSide;
    static constexpr std::uint32_t kBudget = 32;    // pages composited in a frame
    static constexpr std::uint64_t kKeepFrames = 90; // only every 64th pixel marks its pages in a frame
    static constexpr std::uint32_t kNoSource = 255;
    // Added to the level a pixel picks. A little below 0 makes up for the blur of filtering twice; it rises while
    // more pages are in view than the atlas holds, up to a point where pixels had better shade themselves.
    static constexpr float kSharpest = -0.5f, kSoftest = 0.75f;

    struct Page { std::uint32_t level{}; std::int32_t x{}, z{}; };
    struct Work { std::uint32_t slot{}; Page page{}; };

    [[nodiscard]] static constexpr double page_size(std::uint32_t level) noexcept { return static_cast<double>(1u << level); }
    [[nodiscard]] static constexpr double texel_size(std::uint32_t level) noexcept { return page_size(level) / kTexels; }
    // The finest height and splat level that a page is made from; the pixel path switches at the same detail.
    [[nodiscard]] static constexpr std::uint32_t surface_level(std::uint32_t level) noexcept { return level <= 4 ? 0u : level <= 6 ? 1u : 2u; }
    [[nodiscard]] static constexpr std::uint32_t entry(const Page& p) noexcept {
        return p.level * kSide * kSide + (static_cast<std::uint32_t>(p.z) & (kSide - 1)) * kSide + (static_cast<std::uint32_t>(p.x) & (kSide - 1));
    }

    GroundPages() { reset(); }
    void reset();
    // Moves the windows. Pages that fall outside are dropped: their entries now belong to others.
    void move(double x, double z);
    [[nodiscard]] std::array<std::int32_t, 2> centre(std::uint32_t level) const noexcept { return centre_[level]; }

    // Takes in, and clears, the marks of a finished frame. Call before the window moves on.
    void read(std::span<std::uint32_t> marks);
    // New heights or materials: the pages made from them, or from something coarser in their place, are out of date.
    void surface_changed(std::uint32_t level, double x0, double z0, double size);
    // Pages to composite now, coarse ones first so that there is always something to fall back on.
    // source(page) names the coarsest surface level the page has to be made from, or kNoSource to wait.
    template<class Source> std::span<const Work> plan(Source&& source) {
        return plan(+[](void* user, const Page& p) -> std::uint32_t { return (*static_cast<std::remove_reference_t<Source>*>(user))(p); },
                    const_cast<void*>(static_cast<const void*>(&source)));
    }
    // The frame that would have composited the last plan was never submitted.
    void cancel();

    [[nodiscard]] std::span<const std::uint32_t, kEntries> table() const noexcept { return table_; } // slot + 1, or 0
    [[nodiscard]] float bias() const noexcept { return bias_; }
    [[nodiscard]] std::uint32_t resident() const noexcept { return kSlots - static_cast<std::uint32_t>(free_.size()); }
    [[nodiscard]] std::uint32_t waiting() const noexcept { return waiting_; }
    [[nodiscard]] std::uint64_t composed() const noexcept { return composed_; }

private:
    struct Slot { Page page{}; std::uint32_t entry{}, source{}; bool used{}, stale{}; };
    struct Active { std::uint32_t entry{}; Page page{}; };
    [[nodiscard]] bool inside(const Page& p) const noexcept {
        constexpr std::int32_t half = kSide / 2;
        const auto& c = centre_[p.level];
        return p.x >= c[0] - half && p.x < c[0] + half && p.z >= c[1] - half && p.z < c[1] + half;
    }
    std::span<const Work> plan(std::uint32_t (*source)(void*, const Page&), void* user);
    [[nodiscard]] Page page(std::uint32_t e) const noexcept; // the one page of the window that an entry stands for
    void drop(std::uint32_t e);
    void list_spare();
    [[nodiscard]] bool wanted(std::uint32_t e) const noexcept { return wanted_[e] && wanted_[e] + kKeepFrames >= frame_; }
    std::array<std::uint32_t, kEntries> table_{};
    std::array<std::uint64_t, kEntries> wanted_{}; // the last frame that asked, 0 = never
    std::array<Slot, kSlots> slots_{};
    std::array<std::array<std::int32_t, 2>, kLevels> centre_{};
    std::vector<Active> active_, missing_; // wanted entries; those without an up-to-date page
    std::vector<std::uint32_t> free_, spare_;
    std::vector<Work> last_;
    std::uint64_t frame_{1}, composed_{};
    std::uint32_t waiting_{};
    float bias_{kSharpest};
    bool placed_{};
};

} // namespace sage2::render
