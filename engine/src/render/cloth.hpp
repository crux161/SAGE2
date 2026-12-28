// SPDX-License-Identifier: Apache-2.0
// M9 cloth, GPU half: banners, curtains and ropes in the wind of the field bus. The model is in shaders/world_cloth.slang.
// Cosmetic: nothing reads it back. Whoever owns one says every frame which cloths there are; a cloth keeps its motion for as
// long as its key comes back.
#pragma once
#include "math.hpp"
#include "../world/weather.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <vector>
#if defined(SAGE2_WITH_GRAPHICS)
#include "render_graph.hpp"
#include <vk_mem_alloc.h>
#include <volk.h>
#endif

namespace sage2::render {

inline constexpr std::uint32_t kClothSlots = 128, kClothNodes = 448, kClothTriangles = 768, kClothBodies = 24; // world_cloth.slangh
inline constexpr double kClothStep = 1.0 / 960.0;   // seconds
inline constexpr std::uint32_t kClothMostSteps = 32; // in one frame; below 30 frames a second cloth slows down
inline constexpr double kClothMoves = 150.0;        // m from the eye; beyond, a cloth keeps the shape it has
inline constexpr double kClothUnseen = 40.0;        // m; and behind the eye already from here
inline constexpr float kClothCalm = 0.3f;           // m/s of wind that moves no cloth
inline constexpr double kClothRest = 5.0;           // s in calm air until it hangs still and sleeps
inline constexpr std::uint32_t kRopeSides = 9;      // corners around a rope, the first and the last at one place

enum class ClothHold : std::uint32_t { Top, Side, TopAndSide, Corners, Ends, OneEnd }; // the last two are ropes

struct ClothShape {
    ClothHold hold{ClothHold::Top};
    std::uint32_t cols{17}, rows{25};    // nodes, at most kClothNodes and kClothTriangles; a rope has one column and at most 49 rows
    float width{1.0f}, height{2.0f};     // m; a rope's height is its length
    float gathered{1.0f};                // width of what holds it over its own: below 1 it hangs in folds
    float weight{0.2f};                  // kg/m^2; of a rope kg/m
    float stiff{0.04f};                  // 0 .. 0.1, how far it resists sharp folds
    float radius{0.0f};                  // m, of a rope
    float flutter{0.22f};                // share of the wind in eddies smaller than a metre
    math::Vec3 end{};                    // of a rope held at both ends, from its holder and in its directions
    friend bool operator==(const ClothShape& a, const ClothShape& b) noexcept {
        return a.hold == b.hold && a.cols == b.cols && a.rows == b.rows && a.width == b.width && a.height == b.height && a.gathered == b.gathered && a.weight == b.weight &&
               a.stiff == b.stiff && a.radius == b.radius && a.flutter == b.flutter && a.end.x == b.end.x && a.end.y == b.end.y && a.end.z == b.end.z;
    }
};
struct ClothItem {
    std::uint64_t key{};                 // not 0
    ClothShape shape;
    world::WorldPos at{};                // middle of its upper edge, or its upper corner at the side that is held, or a rope's first end
    float turn[4]{0, 0, 0, 1};           // of the holder: cloth hangs along its x (width) and -y, and shows its front to +z
    math::Vec3 wall{};                   // unit normal of a wall behind it, 0 = none
    float wall_gap{0.1f};                // m from `at` back to that wall
    double floor{-1e9};                  // y
    float color[3]{0.6f, 0.08f, 0.05f};
    float pattern{};
};
struct ClothBodyNow { std::uint32_t id{}; world::WorldPos a{}, b{}; float radius{}, grip{0.4f}; }; // a capsule, and the friction of cloth on it

struct ClothFrame {
    std::span<const ClothItem> cloths;   // nearest first; what does not fit is left out
    std::span<const ClothBodyNow> bodies;
    world::WorldPos origin{}, eye{};     // the render origin
    math::Vec3 forward{};                // of the eye, 0 = cloth behind it moves as well
    double time{};                       // s, of the picture's weather
    float wind{};                        // m/s, the most that there is near the eye
    float fixture[4]{};                  // tests: the wind
};

struct ClothRecord { float place[4], from[4], to[4], turn_from[4], turn_to[4], shift[4], wall[4], stuff[4], color[4]; std::uint32_t info[4]; };
struct ClothNode { float place[3], reach; std::uint32_t tether, pad[3]; };
struct ClothShown { float at[3]; std::uint32_t normal; float was[3]; std::uint32_t uv; };
struct ClothBody { float a[4], b[4], a_was[4], b_was[4]; };
struct ClothUniforms { float step[4]; std::uint32_t info[4]; float fixture[4]; ClothBody bodies[kClothBodies]; std::uint32_t active[kClothSlots]; };
static_assert(sizeof(ClothRecord) == 160 && sizeof(ClothNode) == 32 && sizeof(ClothShown) == 32 && sizeof(ClothUniforms) == 48 + kClothBodies * 64 + kClothSlots * 4);

// Where every node hangs before anything moves, and what holds it. False if the shape is not one that fits.
[[nodiscard]] bool cloth_nodes(const ClothShape& s, std::span<ClothNode, kClothNodes> out) noexcept;

#if defined(SAGE2_WITH_GRAPHICS)
struct ClothShadersSpv { std::span<const std::uint32_t> begin_cs, step_cs, finish_cs; };

class Cloth {
public:
    struct Wind { VkBuffer fields{}; VkImageView air{}; VkSampler sampler{}; }; // tests have none
    struct Drawn { std::uint32_t slot{}, vertices{}; math::Vec3 middle{}; float reach{}; }; // from the render origin
    Cloth() = default;
    Cloth(const Cloth&) = delete;
    Cloth& operator=(const Cloth&) = delete;
    ~Cloth() { destroy(); }
    [[nodiscard]] bool initialize(VkDevice device, const VolkDeviceTable* d, VmaAllocator allocator, VkPipelineCache cache, const ClothShadersSpv& spv, const Wind& wind);
    void destroy() noexcept;
    void plan(const ClothFrame& f); // once per frame, with no frame in flight
    // `reads` are what the wind comes from.
    void record(RenderGraph& rg, std::span<const std::pair<GraphResourceId, GraphAccess>> reads);
    void release(RenderGraph& rg) const;
    void frame_lost() noexcept;

    [[nodiscard]] std::span<const Drawn> drawn() const noexcept { return drawn_; }
    [[nodiscard]] std::uint32_t moving() const noexcept { return moving_; } // cloths that were simulated in this frame
    [[nodiscard]] std::uint32_t steps() const noexcept { return steps_; }
    [[nodiscard]] VkBuffer table() const noexcept { return table_.buffer; }
    [[nodiscard]] VkBuffer shown() const noexcept { return shown_.buffer; }
    GraphResourceId rg_shown{};

private:
    struct Buffer { VkBuffer buffer{}; VmaAllocation memory{}; void* mapped{}; VkDeviceSize size{}; };
    struct Slot {
        std::uint64_t key{}; ClothShape shape; world::WorldPos base{}, at{}; float turn[4]{};
        double awake_until{}; bool fresh{}, moved{}, seen{};
    };
    [[nodiscard]] bool make(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    void solve(VkCommandBuffer cmd) const;
    VkDevice device_{}; const VolkDeviceTable* d_{}; VmaAllocator allocator_{};
    VkDescriptorSetLayout layout_{}; VkDescriptorPool pool_{}; VkDescriptorSet set_{}; VkPipelineLayout pl_{};
    VkPipeline pipes_[3]{};
    Buffer ubo_, table_, nodes_, spots_, guesses_, winds_, shown_;
    std::array<Slot, kClothSlots> slots_{};
    std::array<ClothBodyNow, kClothBodies> bodies_was_{};
    std::size_t bodies_count_{};
    std::vector<Drawn> drawn_;
    double time_was_{}, owed_{};
    std::uint32_t steps_{}, moving_{}, active_{}, side_{}, side_now_{};
    bool started_{}, ready_{}, were_ready_{};
};
#endif

} // namespace sage2::render
