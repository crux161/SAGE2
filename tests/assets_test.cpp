// SPDX-License-Identifier: Apache-2.0
#include "assets.hpp"
#include "result_check.hpp"
#include <memory>
#include <type_traits>

using namespace sage2;
static_assert(!std::is_same_v<MeshHandle, TextureHandle>);
static_assert(make_handle(0xabcdef, 0x12345678, SAGE2_ASSET_SHADER) == UINT64_C(0x0412345678abcdef));

int main() {
    GenerationSource versions;
    AssetPool<int, SAGE2_ASSET_MESH> pool{versions, 2};
    CHECK(!pool.get(0));
    const auto first = pool.insert(12);
    const auto second = pool.insert(34);
    CHECK(first && second && pool.size() == 2);
    CHECK(**pool.get(*first) == 12 && **pool.get(*second) == 34);
    CHECK(error_of(pool.insert(56)) == SAGE2_ERROR_CAPACITY);
    CHECK(error_of(pool.get(make_handle(123, 1, SAGE2_ASSET_MESH))) == SAGE2_ERROR_HANDLE);
    CHECK(error_of(pool.get(make_handle(0, 0, SAGE2_ASSET_MESH))) == SAGE2_ERROR_HANDLE);
    CHECK(error_of(pool.get(make_handle(0, 1, SAGE2_ASSET_TEXTURE))) == SAGE2_ERROR_ASSET_TYPE);
    CHECK(pool.erase(first->value));
    CHECK(error_of(pool.get(*first)) == SAGE2_ERROR_HANDLE);
    CHECK(error_of(pool.erase(first->value)) == SAGE2_ERROR_HANDLE);
    const auto replacement = pool.insert(56);
    CHECK(replacement && asset_slot(replacement->value) == asset_slot(first->value));
    CHECK(asset_generation(replacement->value) > asset_generation(first->value));
    CHECK(!pool.get(*first) && **pool.get(*replacement) == 56);
    CHECK(**pool.get(*second) == 34); // Erasing one slot never swaps another slot's identity.

    AssetPool<int, SAGE2_ASSET_MESH> other{versions, 2};
    const auto foreign = other.insert(99);
    CHECK(foreign && !other.get(*replacement) && !pool.get(*foreign));

    GenerationSource final_version{UINT32_MAX, UINT32_MAX};
    AssetPool<int, SAGE2_ASSET_SHADER> retired{final_version, 1};
    const auto last = retired.insert(7);
    CHECK(last && asset_generation(last->value) == UINT32_MAX);
    CHECK(retired.erase(last->value));
    CHECK(error_of(retired.insert(8)) == SAGE2_ERROR_CAPACITY);
    CHECK(!retired.get(*last));
    GenerationSource short_source{1, 2};
    AssetPool<int, SAGE2_ASSET_TEXTURE> bounded{short_source};
    CHECK(bounded.insert(1) && bounded.insert(2));
    CHECK(error_of(bounded.insert(3)) == SAGE2_ERROR_CAPACITY);
    CHECK(bounded.size() == 2 && !short_source.acquire());

    // Nontrivial values survive vector growth and are destroyed on erase.
    auto lifetime = std::make_shared<int>(42);
    AssetPool<std::shared_ptr<int>, SAGE2_ASSET_MATERIAL> owners{versions};
    const auto owned = owners.insert(lifetime);
    for (int i = 0; i < 1000; ++i) { CHECK(owners.insert(nullptr)); }
    CHECK(owned && lifetime.use_count() == 2 && ***owners.get(*owned) == 42);
    CHECK(owners.erase(owned->value) && lifetime.use_count() == 1);

    AssetRegistry registry;
    CHECK(error_of(registry.insert(0, first->value)) == SAGE2_ERROR_ARGUMENT);
    CHECK(error_of(registry.insert(1, 0)) == SAGE2_ERROR_ARGUMENT);
    CHECK(error_of(registry.insert(1, make_handle(0, 0, SAGE2_ASSET_MESH))) == SAGE2_ERROR_ARGUMENT);
    CHECK(error_of(registry.find(0)) == SAGE2_ERROR_ARGUMENT);
    CHECK(error_of(registry.find(123)) == SAGE2_ERROR_NOT_FOUND);
    CHECK(registry.insert(UINT64_MAX, replacement->value));
    CHECK(error_of(registry.insert(UINT64_MAX, second->value)) == SAGE2_ERROR_ALREADY_EXISTS);
    CHECK(*registry.find(UINT64_MAX) == replacement->value);
    for (std::uint64_t i = 1; i <= 10000; ++i) { CHECK(registry.insert(i, second->value)); }
    for (std::uint64_t i = 1; i <= 10000; ++i) { CHECK(*registry.find(i) == second->value); }
    CHECK(registry.erase(UINT64_MAX));
    CHECK(error_of(registry.erase(UINT64_MAX)) == SAGE2_ERROR_NOT_FOUND);
    CHECK(error_of(registry.erase(0)) == SAGE2_ERROR_ARGUMENT);
    CHECK(registry.size() == 10000);

    Assets assets{versions, 1};
    for (Sage2AssetType type = 1; type <= 4; ++type) {
        const auto handle = assets.create(type, type, Sage2AssetData{64, type});
        CHECK(handle && asset_type(*handle) == type);
        CHECK(assets.info(*handle)->guid == type && assets.info(*handle)->data.byte_size == 64);
        CHECK(*assets.find(type, type) == *handle);
        CHECK(error_of(assets.create(type, type, {})) == SAGE2_ERROR_ALREADY_EXISTS);
        CHECK(error_of(assets.create(type + 100, type, {})) == SAGE2_ERROR_CAPACITY);
        CHECK(assets.erase(*handle));
        CHECK(!assets.info(*handle) && error_of(assets.find(type, type)) == SAGE2_ERROR_NOT_FOUND);
        CHECK(assets.create(type, type, {})); // GUID can be reused, old handles stay stale.
        CHECK(!assets.info(*handle));
    }
    CHECK(error_of(assets.create(0, SAGE2_ASSET_MESH, {})) == SAGE2_ERROR_ARGUMENT);
    CHECK(error_of(assets.create(50, 255, {})) == SAGE2_ERROR_ARGUMENT);
    CHECK(error_of(assets.info(UINT64_MAX)) == SAGE2_ERROR_HANDLE);
    puts("AssetPool/AssetRegistry: lookup, reuse, typing, ownership, exhaustion and rehash passed");
}
