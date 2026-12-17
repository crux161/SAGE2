// SPDX-License-Identifier: Apache-2.0
#include "scene.hpp"
#include "result_check.hpp"
#include <array>
#include <limits>
#include <type_traits>
using namespace sage2;
static_assert(std::is_same_v<decltype(std::declval<Scene>().registry()), entt::basic_registry<std::uint64_t>&>);
int main() {
    GenerationSource versions;
    Scene scene{versions, 2};
    const auto first = scene.create();
    const auto second = scene.create();
    CHECK(first && second && *first != *second);
    CHECK(*first > UINT32_MAX); // No 32-bit truncation at the C waist.
    CHECK(scene.transform(*first)->rotation.w == 1 && scene.transform(*first)->scale.x == 1);
    Transform transform{{1, 2, 3}, {0, 0, 0.5f, 0.5f}, {-1, 2, 4}};
    CHECK(scene.set_transform(*first, transform));
    CHECK(scene.transform(*first)->position.z == 3 && scene.transform(*first)->scale.x == -1);
    auto invalid = transform;
    invalid.position.x = std::numeric_limits<float>::quiet_NaN();
    CHECK(error_of(scene.set_transform(*first, invalid)) == SAGE2_ERROR_ARGUMENT);
    invalid = transform; invalid.rotation = {};
    CHECK(error_of(scene.set_transform(*first, invalid)) == SAGE2_ERROR_ARGUMENT);
    CHECK(scene.transform(*first)->position.x == 1);
    CHECK(error_of(scene.renderable(*first)) == SAGE2_ERROR_NOT_FOUND);
    CHECK(scene.set_renderable(*first, Renderable{42, 84}));
    auto view = scene.registry().view<Transform, Renderable>();
    std::size_t draws = 0;
    for (const auto entity : view) {
        CHECK(entity == *first);
        CHECK(view.get<Transform>(entity).position.x == 1);
        CHECK(view.get<Renderable>(entity).mesh == 42);
        ++draws;
    }
    CHECK(draws == 1);
    const std::array<Sage2Entity, 2> ids{*first, *second};
    std::array<Transform, 2> output{};
    CHECK(scene.read_transforms(ids, output));
    CHECK(output[0].position.x == 1 && output[1].rotation.w == 1);
    CHECK(error_of(scene.create()) == SAGE2_ERROR_CAPACITY);
    CHECK(scene.destroy(*first));
    CHECK(!scene.transform(*first) && !scene.renderable(*first));
    output[0].position.x = 99;
    CHECK(error_of(scene.read_transforms(ids, output)) == SAGE2_ERROR_HANDLE);
    CHECK(output[0].position.x == 99);
    CHECK(error_of(scene.destroy(*first)) == SAGE2_ERROR_HANDLE);
    const auto replacement = scene.create();
    CHECK(replacement && entt::to_entity(*replacement) == entt::to_entity(*first));
    CHECK(*replacement != *first && !scene.transform(*first));
    CHECK(scene.transform(*second));
    Scene other{versions, 1};
    const auto foreign = other.create();
    CHECK(foreign && !scene.transform(*foreign) && !other.transform(*replacement));
    CHECK(!scene.transform(SAGE2_INVALID_ENTITY));
    GenerationSource end{UINT32_MAX - 1u, UINT32_MAX - 1u};
    Scene bounded{end, 1};
    const auto last = bounded.create();
    CHECK(last && bounded.destroy(*last));
    CHECK(error_of(bounded.create()) == SAGE2_ERROR_CAPACITY);
    CHECK(!bounded.transform(*last));
    puts("EnTT: 64-bit transform/renderable round-trip, extraction, stale/cross-world IDs passed");
}
