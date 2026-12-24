// SPDX-License-Identifier: Apache-2.0
#include "ground_pages.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sage2::render {

void GroundPages::reset() {
    table_.fill(0); wanted_.fill(0); slots_.fill({}); last_.clear(); active_.clear();
    free_.clear();
    for (std::uint32_t i = kSlots; i-- > 0;) free_.push_back(i);
    placed_ = false;
    frame_ = 1; composed_ = 0; waiting_ = 0; bias_ = kSharpest;
}

void GroundPages::move(double x, double z) {
    bool moved = false;
    for (std::uint32_t l = 0; l < kLevels; ++l) {
        const std::array<std::int32_t, 2> next{static_cast<std::int32_t>(std::floor(x / page_size(l))), static_cast<std::int32_t>(std::floor(z / page_size(l)))};
        moved = moved || next != centre_[l];
        centre_[l] = next;
    }
    if (moved && placed_) {
        for (std::uint32_t i = 0; i < kSlots; ++i) if (slots_[i].used && !inside(slots_[i].page)) { wanted_[slots_[i].entry] = 0; drop(slots_[i].entry); }
        std::erase_if(active_, [&](const Active& a) { if (inside(a.page)) return false; wanted_[a.entry] = 0; return true; });
    }
    placed_ = true;
}

void GroundPages::read(std::span<std::uint32_t> marks) {
    if (!placed_) return;
    std::uint32_t* const m = marks.data();
    for (std::uint32_t e = 0; e < kEntries; e += 4) { // almost all are 0
        std::uint64_t four[2];
        std::memcpy(four, m + e, sizeof four);
        if (!(four[0] | four[1])) continue;
        for (std::uint32_t i = e; i < e + 4; ++i) {
            if (!m[i]) continue;
            if (!wanted(i)) active_.push_back({i, page(i)});
            wanted_[i] = frame_; m[i] = 0;
        }
    }
}

void GroundPages::surface_changed(std::uint32_t level, double x0, double z0, double size) {
    for (auto& s : slots_) {
        if (!s.used || level < surface_level(s.page.level) || level > s.source) continue;
        const double page_m = page_size(s.page.level), margin = 2.0 * static_cast<double>(1u << (2 * level)) + kBorder * texel_size(s.page.level);
        const double px = s.page.x * page_m, pz = s.page.z * page_m;
        if (px + page_m + margin > x0 && px - margin < x0 + size && pz + page_m + margin > z0 && pz - margin < z0 + size) s.stale = true;
    }
}

std::span<const GroundPages::Work> GroundPages::plan(std::uint32_t (*source)(void*, const Page&), void* user) {
    ++frame_;
    last_.clear(); missing_.clear(); spare_.clear();
    waiting_ = 0;
    std::erase_if(active_, [&](const Active& a) { return !wanted(a.entry); });
    for (const auto& a : active_) if (const std::uint32_t at = table_[a.entry]; !at || slots_[at - 1].stale) missing_.push_back(a);
    std::sort(missing_.begin(), missing_.end(), [](const Active& a, const Active& b) { return a.entry > b.entry; }); // entries go up with the level
    bool full = false, listed = false;
    for (const auto& [e, p] : missing_) {
        if (last_.size() == kBudget || (full && !table_[e])) { ++waiting_; continue; }
        const std::uint32_t from = source(user, p);
        if (from == kNoSource) continue;
        std::uint32_t slot = table_[e] - 1;
        if (!table_[e]) {
            if (free_.empty()) {
                if (!listed) { list_spare(); listed = true; }
                if (spare_.empty()) { ++waiting_; full = true; continue; } // everything is in view: these pixels shade themselves
                drop(slots_[spare_.back()].entry);
                spare_.pop_back();
            }
            slot = free_.back();
            free_.pop_back();
        }
        slots_[slot] = {p, e, from, true, false};
        table_[e] = slot + 1;
        last_.push_back({slot, p});
    }
    composed_ += last_.size();
    // Demand follows a change of the bias only as old marks expire, so both ways are slow.
    if (full) bias_ = std::min(bias_ + 0.01f, kSoftest);
    else if (active_.size() < kSlots * 7 / 10) bias_ = std::max(bias_ - 0.002f, kSharpest);
    return last_;
}

void GroundPages::cancel() {
    for (const auto& w : last_) drop(entry(w.page));
    composed_ -= last_.size();
    last_.clear();
}

GroundPages::Page GroundPages::page(std::uint32_t e) const noexcept {
    const std::uint32_t l = e / (kSide * kSide), i = e % (kSide * kSide);
    const auto at = [](std::uint32_t k, std::int32_t c) {
        const std::int32_t first = c - static_cast<std::int32_t>(kSide / 2);
        return first + static_cast<std::int32_t>((k - static_cast<std::uint32_t>(first)) & (kSide - 1));
    };
    return {l, at(i % kSide, centre_[l][0]), at(i / kSide, centre_[l][1])};
}

void GroundPages::drop(std::uint32_t e) {
    if (!table_[e]) return;
    const std::uint32_t slot = table_[e] - 1;
    table_[e] = 0; slots_[slot] = {};
    free_.push_back(slot);
}

// Slots whose page nobody wants, the one longest unwanted last.
void GroundPages::list_spare() {
    for (std::uint32_t i = 0; i < kSlots; ++i) if (slots_[i].used && !wanted(slots_[i].entry)) spare_.push_back(i);
    std::sort(spare_.begin(), spare_.end(), [&](std::uint32_t a, std::uint32_t b) { return wanted_[slots_[a].entry] > wanted_[slots_[b].entry]; });
}

} // namespace sage2::render
