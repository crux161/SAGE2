// SPDX-License-Identifier: Apache-2.0
#include "lz4_block.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace sage2::world {
namespace {
constexpr std::size_t kMinMatch = 4, kLastLiterals = 5, kMatchGuard = 12;
std::uint32_t load32(const std::byte* p) noexcept { std::uint32_t v; std::memcpy(&v, p, 4); return v; }
} // namespace

std::size_t lz4_compress(std::span<const std::byte> in, std::span<std::byte> out) noexcept {
    if (in.size() > 65536u) return 0;
    std::array<std::uint32_t, 4096> table{}; // position + 1
    std::size_t ip = 0, anchor = 0, op = 0;
    auto put_len = [&](std::size_t n) {
        for (; n >= 255u; n -= 255u) out[op++] = std::byte{255};
        out[op++] = static_cast<std::byte>(n);
    };
    auto emit = [&](std::size_t literals, std::size_t offset, std::size_t match) -> bool {
        if (op + 1 + literals + literals / 255 + 1 + 2 + match / 255 + 1 > out.size()) return false;
        const std::size_t m = match ? match - kMinMatch : 0;
        out[op++] = static_cast<std::byte>((std::min<std::size_t>(literals, 15) << 4) | std::min<std::size_t>(m, 15));
        if (literals >= 15) put_len(literals - 15);
        if (literals) std::memcpy(out.data() + op, in.data() + anchor, literals);
        op += literals;
        if (match) {
            out[op++] = static_cast<std::byte>(offset & 0xffu);
            out[op++] = static_cast<std::byte>(offset >> 8);
            if (m >= 15) put_len(m - 15);
        }
        return true;
    };
    if (in.size() > kMatchGuard) {
        const std::size_t limit = in.size() - kMatchGuard, match_limit = in.size() - kLastLiterals;
        while (ip < limit) {
            const std::uint32_t v = load32(in.data() + ip);
            const std::uint32_t h = (v * 2654435761u) >> 20;
            const std::size_t cand = table[h];
            table[h] = static_cast<std::uint32_t>(ip + 1);
            if (!cand || ip - (cand - 1) > 65535u || load32(in.data() + cand - 1) != v) { ++ip; continue; }
            const std::size_t ref = cand - 1;
            std::size_t len = kMinMatch;
            while (ip + len < match_limit && in[ref + len] == in[ip + len]) ++len;
            if (!emit(ip - anchor, ip - ref, len)) return 0;
            ip += len;
            anchor = ip;
        }
    }
    return emit(in.size() - anchor, 0, 0) ? op : 0;
}

bool lz4_decompress(std::span<const std::byte> in, std::span<std::byte> out) noexcept {
    std::size_t ip = 0, op = 0;
    auto extend = [&](std::size_t& n) {
        if (n != 15) return true;
        for (;;) {
            if (ip >= in.size()) return false;
            const auto b = std::to_integer<std::size_t>(in[ip++]);
            n += b;
            if (n > out.size()) return false;
            if (b != 255) return true;
        }
    };
    while (ip < in.size()) {
        const auto token = std::to_integer<std::size_t>(in[ip++]);
        std::size_t literals = token >> 4;
        if (!extend(literals) || literals > in.size() - ip || literals > out.size() - op) return false;
        if (literals) std::memcpy(out.data() + op, in.data() + ip, literals);
        ip += literals; op += literals;
        if (ip == in.size()) return op == out.size();
        if (in.size() - ip < 2) return false;
        const std::size_t offset = std::to_integer<std::size_t>(in[ip]) | (std::to_integer<std::size_t>(in[ip + 1]) << 8);
        ip += 2;
        std::size_t match = token & 15u;
        if (!extend(match)) return false;
        match += kMinMatch;
        if (offset == 0 || offset > op || match > out.size() - op) return false;
        if (offset >= match) std::memcpy(out.data() + op, out.data() + op - offset, match);
        else for (std::size_t i = 0; i < match; ++i) out[op + i] = out[op + i - offset];
        op += match;
    }
    return false; // a valid block always ends with a literal run
}

void shuffle32(std::span<const std::byte> in, std::span<std::byte> out) noexcept {
    const std::size_t rows = in.size() / 32u;
    for (std::size_t k = 0; k < 32u; ++k)
        for (std::size_t r = 0; r < rows; ++r) out[k * rows + r] = in[r * 32u + k];
    std::copy(in.begin() + static_cast<std::ptrdiff_t>(rows * 32u), in.end(), out.begin() + static_cast<std::ptrdiff_t>(rows * 32u));
}
void unshuffle32(std::span<const std::byte> in, std::span<std::byte> out) noexcept {
    const std::size_t rows = in.size() / 32u;
    for (std::size_t k = 0; k < 32u; ++k)
        for (std::size_t r = 0; r < rows; ++r) out[r * 32u + k] = in[k * rows + r];
    std::copy(in.begin() + static_cast<std::ptrdiff_t>(rows * 32u), in.end(), out.begin() + static_cast<std::ptrdiff_t>(rows * 32u));
}
} // namespace sage2::world
