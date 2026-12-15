// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <sage2/sage2_abi.h>
#include <cstdlib> // unordered_dense's no-exceptions path calls ::abort.
#include <ankerl/unordered_dense.h>
#include <atomic>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace sage2 {
template<class T> using Result = std::expected<T, Sage2Result>;
inline constexpr std::uint32_t asset_slot_count = 1u << 24;
inline constexpr std::uint32_t no_slot = UINT32_MAX;

[[nodiscard]] constexpr bool valid_type(Sage2AssetType type) noexcept {
    return type >= SAGE2_ASSET_MESH && type <= SAGE2_ASSET_SHADER;
}
[[nodiscard]] constexpr Sage2AssetType asset_type(Sage2AssetHandle handle) noexcept {
    return static_cast<Sage2AssetType>(handle >> 56);
}
[[nodiscard]] constexpr std::uint32_t asset_slot(Sage2AssetHandle handle) noexcept {
    return static_cast<std::uint32_t>(handle & (asset_slot_count - 1u));
}
[[nodiscard]] constexpr std::uint32_t asset_generation(Sage2AssetHandle handle) noexcept {
    return static_cast<std::uint32_t>(handle >> 24);
}
[[nodiscard]] constexpr Sage2AssetHandle make_handle(std::uint32_t slot,
                                                    std::uint32_t generation,
                                                    Sage2AssetType type) noexcept {
    return (std::uint64_t{type} << 56) | (std::uint64_t{generation} << 24) | slot;
}
[[nodiscard]] constexpr bool valid_handle_shape(Sage2AssetHandle handle) noexcept {
    return valid_type(asset_type(handle)) && asset_generation(handle) != 0;
}

// One process-lifetime source is shared by all engine worlds/pools. Generations
// never repeat, preventing cross-world or recreated-engine aliases. Exhaustion
// fails explicitly rather than wrapping. Tests can use a small bounded source.
class GenerationSource {
public:
    explicit GenerationSource(std::uint32_t first = 1, std::uint32_t last = UINT32_MAX - 1u)
        : next_{first}, last_{last} {}
    [[nodiscard]] Result<std::uint32_t> acquire() noexcept {
        auto value = next_.load(std::memory_order_relaxed);
        while (value != 0 && value <= last_) {
            if (next_.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
                return static_cast<std::uint32_t>(value);
            }
        }
        return std::unexpected(SAGE2_ERROR_CAPACITY);
    }
private:
    std::atomic<std::uint64_t> next_;
    const std::uint32_t last_;
};

template<Sage2AssetType Type> struct AssetHandle {
    std::uint64_t value{};
    friend bool operator==(AssetHandle, AssetHandle) = default;
};
using MeshHandle = AssetHandle<SAGE2_ASSET_MESH>;
using TextureHandle = AssetHandle<SAGE2_ASSET_TEXTURE>;
using MaterialHandle = AssetHandle<SAGE2_ASSET_MATERIAL>;
using ShaderHandle = AssetHandle<SAGE2_ASSET_SHADER>;

// Slot indices remain stable across vector growth. Returned pointers are
// borrowed only until mutation; iteration/render extraction must not mutate pools.
template<class T, Sage2AssetType Type> class AssetPool {
    static_assert(Type >= SAGE2_ASSET_MESH && Type <= SAGE2_ASSET_SHADER);
    static_assert(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_destructible_v<T>);
    struct Slot {
        std::optional<T> value;
        std::uint32_t generation{};
        std::uint32_t next_free{no_slot};
    };
public:
    using Handle = AssetHandle<Type>;
    explicit AssetPool(GenerationSource& generations, std::uint32_t capacity = asset_slot_count)
        : generations_{generations}, capacity_{capacity > asset_slot_count ? asset_slot_count : capacity} {}
    AssetPool(const AssetPool&) = delete;
    AssetPool& operator=(const AssetPool&) = delete;

    [[nodiscard]] Result<Handle> insert(T value) {
        if (free_ == no_slot && slots_.size() >= capacity_) {
            return std::unexpected(SAGE2_ERROR_CAPACITY);
        }
        const auto generation = generations_.acquire();
        if (!generation) { return std::unexpected(generation.error()); }
        std::uint32_t index;
        if (free_ != no_slot) {
            index = free_;
            free_ = slots_[index].next_free;
        } else {
            index = static_cast<std::uint32_t>(slots_.size());
            slots_.emplace_back();
        }
        auto& slot = slots_[index];
        slot.value.emplace(std::move(value));
        slot.generation = *generation;
        slot.next_free = no_slot;
        ++size_;
        return Handle{make_handle(index, slot.generation, Type)};
    }

    [[nodiscard]] Result<const T*> get(Sage2AssetHandle handle) const noexcept {
        if (handle == SAGE2_INVALID_ASSET) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        if (asset_type(handle) != Type) { return std::unexpected(SAGE2_ERROR_ASSET_TYPE); }
        const auto index = asset_slot(handle);
        if (index >= slots_.size()) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        const auto& slot = slots_[index];
        if (!slot.value || slot.generation != asset_generation(handle)) {
            return std::unexpected(SAGE2_ERROR_HANDLE);
        }
        return &*slot.value;
    }
    [[nodiscard]] Result<const T*> get(Handle handle) const noexcept { return get(handle.value); }

    [[nodiscard]] Result<T*> edit(Sage2AssetHandle handle) noexcept {
        const auto value = get(handle);
        if (!value) return std::unexpected(value.error());
        return const_cast<T*>(*value);
    }
    template<class F> void for_each(F&& callback) const {
        for (std::uint32_t i = 0; i < slots_.size(); ++i) {
            const auto& slot = slots_[i];
            if (slot.value) callback(make_handle(i, slot.generation, Type), *slot.value);
        }
    }

    [[nodiscard]] Result<void> erase(Sage2AssetHandle handle) noexcept {
        const auto found = get(handle);
        if (!found) { return std::unexpected(found.error()); }
        auto& slot = slots_[asset_slot(handle)];
        slot.value.reset();
        // A maximal generation is permanently retired, never wrapped.
        if (slot.generation != UINT32_MAX) {
            slot.next_free = free_;
            free_ = asset_slot(handle);
        }
        --size_;
        return {};
    }
    [[nodiscard]] std::uint32_t size() const noexcept { return size_; }
private:
    GenerationSource& generations_;
    const std::uint32_t capacity_;
    std::vector<Slot> slots_;
    std::uint32_t free_{no_slot};
    std::uint32_t size_{};
};

class AssetRegistry {
public:
    [[nodiscard]] Result<void> insert(Sage2AssetGuid guid, Sage2AssetHandle handle) {
        if (guid == 0 || !valid_handle_shape(handle)) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        if (!handles_.try_emplace(guid, handle).second) {
            return std::unexpected(SAGE2_ERROR_ALREADY_EXISTS);
        }
        return {};
    }
    [[nodiscard]] Result<Sage2AssetHandle> find(Sage2AssetGuid guid) const {
        if (guid == 0) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        const auto it = handles_.find(guid);
        if (it == handles_.end()) { return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
        return it->second;
    }
    [[nodiscard]] Result<void> erase(Sage2AssetGuid guid) {
        if (guid == 0) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        if (handles_.erase(guid) == 0) { return std::unexpected(SAGE2_ERROR_NOT_FOUND); }
        return {};
    }
    [[nodiscard]] std::size_t size() const noexcept { return handles_.size(); }
private:
    ankerl::unordered_dense::map<std::uint64_t, Sage2AssetHandle> handles_;
};

// GPU payloads are private, reference-counted objects; their device stays alive
// until the last allocation is released. CPU-only assets have empty payloads.
struct GpuMesh; struct GpuTexture; struct GpuMaterial; struct GpuShader;
struct MeshAsset { Sage2AssetGuid guid; Sage2AssetData data; std::shared_ptr<GpuMesh> gpu{}; };
struct TextureAsset { Sage2AssetGuid guid; Sage2AssetData data; std::shared_ptr<GpuTexture> gpu{}; };
struct MaterialAsset { Sage2AssetGuid guid; Sage2AssetData data; std::shared_ptr<GpuMaterial> gpu{}; };
struct ShaderAsset { Sage2AssetGuid guid; Sage2AssetData data; std::shared_ptr<GpuShader> gpu{}; };

class Assets {
public:
    Assets(GenerationSource& generations, std::uint32_t capacity)
        : meshes{generations, capacity}, textures{generations, capacity},
          materials{generations, capacity}, shaders{generations, capacity} {}
    [[nodiscard]] Result<Sage2AssetHandle> create(Sage2AssetGuid guid, Sage2AssetType type,
                                                Sage2AssetData data) {
        if (guid == 0 || !valid_type(type)) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        if (registry.find(guid)) { return std::unexpected(SAGE2_ERROR_ALREADY_EXISTS); }
        Result<Sage2AssetHandle> handle = std::unexpected(SAGE2_ERROR_ASSET_TYPE);
        switch (type) {
        case SAGE2_ASSET_MESH: handle = add(meshes, MeshAsset{guid, data}); break;
        case SAGE2_ASSET_TEXTURE: handle = add(textures, TextureAsset{guid, data}); break;
        case SAGE2_ASSET_MATERIAL: handle = add(materials, MaterialAsset{guid, data}); break;
        case SAGE2_ASSET_SHADER: handle = add(shaders, ShaderAsset{guid, data}); break;
        }
        if (!handle) { return handle; }
        const auto registered = registry.insert(guid, *handle);
        if (!registered) { return std::unexpected(registered.error()); }
        return handle;
    }
    [[nodiscard]] Result<Sage2AssetInfo> info(Sage2AssetHandle handle) const {
        if (!valid_handle_shape(handle)) { return std::unexpected(SAGE2_ERROR_HANDLE); }
        switch (asset_type(handle)) {
        case SAGE2_ASSET_MESH: return describe(meshes, handle);
        case SAGE2_ASSET_TEXTURE: return describe(textures, handle);
        case SAGE2_ASSET_MATERIAL: return describe(materials, handle);
        case SAGE2_ASSET_SHADER: return describe(shaders, handle);
        default: return std::unexpected(SAGE2_ERROR_HANDLE);
        }
    }
    [[nodiscard]] Result<Sage2AssetHandle> find(Sage2AssetGuid guid, Sage2AssetType type) const {
        if (!valid_type(type)) { return std::unexpected(SAGE2_ERROR_ARGUMENT); }
        const auto handle = registry.find(guid);
        if (!handle) { return handle; }
        if (asset_type(*handle) != type) { return std::unexpected(SAGE2_ERROR_ASSET_TYPE); }
        const auto live = info(*handle);
        if (!live) { return std::unexpected(live.error()); }
        return handle;
    }
    [[nodiscard]] Result<void> erase(Sage2AssetHandle handle) {
        const auto record = info(handle);
        if (!record) { return std::unexpected(record.error()); }
        switch (record->type) {
        case SAGE2_ASSET_MESH: (void)meshes.erase(handle); break;
        case SAGE2_ASSET_TEXTURE: (void)textures.erase(handle); break;
        case SAGE2_ASSET_MATERIAL: (void)materials.erase(handle); break;
        case SAGE2_ASSET_SHADER: (void)shaders.erase(handle); break;
        }
        return registry.erase(record->guid);
    }
    [[nodiscard]] std::vector<Sage2AssetInfo> snapshot() const {
        std::vector<Sage2AssetInfo> values;
        const auto add = [&](const auto& pool) { pool.for_each([&](auto handle, const auto& value) {
            values.push_back(Sage2AssetInfo{value.guid, handle, value.data, asset_type(handle), 0});
        }); };
        add(meshes); add(textures); add(materials); add(shaders);
        return values;
    }
    AssetPool<MeshAsset, SAGE2_ASSET_MESH> meshes;
    AssetPool<TextureAsset, SAGE2_ASSET_TEXTURE> textures;
    AssetPool<MaterialAsset, SAGE2_ASSET_MATERIAL> materials;
    AssetPool<ShaderAsset, SAGE2_ASSET_SHADER> shaders;
private:
    template<class Pool, class T> static Result<Sage2AssetHandle> add(Pool& pool, T value) {
        const auto result = pool.insert(value);
        if (!result) { return std::unexpected(result.error()); }
        return result->value;
    }
    template<class Pool> static Result<Sage2AssetInfo> describe(const Pool& pool, Sage2AssetHandle handle) {
        const auto result = pool.get(handle);
        if (!result) { return std::unexpected(result.error()); }
        return Sage2AssetInfo{.guid = (*result)->guid, .handle = handle, .data = (*result)->data,
                              .type = asset_type(handle), .reserved = 0};
    }
    AssetRegistry registry;
};
} // namespace sage2
