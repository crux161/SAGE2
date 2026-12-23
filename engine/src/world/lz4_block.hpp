// SPDX-License-Identifier: Apache-2.0
// Bounded, allocation-free codec for the public LZ4 *block* format, written for
// SAGE2 so the runtime needs no third-party compression dependency.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace sage2::world {
[[nodiscard]] constexpr std::size_t lz4_bound(std::size_t n) noexcept { return n + n / 255u + 16u; }
// Returns the compressed size, or 0 if `out` is too small. Input is limited to 64 KiB.
[[nodiscard]] std::size_t lz4_compress(std::span<const std::byte> in, std::span<std::byte> out) noexcept;
// True only if the stream is well formed AND fills `out` exactly. Never reads or
// writes out of bounds for hostile input.
[[nodiscard]] bool lz4_decompress(std::span<const std::byte> in, std::span<std::byte> out) noexcept;
// Groups byte k of every 32-byte vertex together; makes float streams compressible.
void shuffle32(std::span<const std::byte> in, std::span<std::byte> out) noexcept;
void unshuffle32(std::span<const std::byte> in, std::span<std::byte> out) noexcept;
} // namespace sage2::world
