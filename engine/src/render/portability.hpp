// SPDX-License-Identifier: Apache-2.0
// Vulkan on a Mac through MoltenVK.
#pragma once
#include <cstring>

namespace sage2::render {
// MoltenVK offers VK_KHR_portability_subset, and a device that offers it must be created with it. Vulkan 1.4.370 dropped that
// provisional extension, so the validation layers since then warn that they do not know its name. That says nothing about the
// caller, and it is the only message that is passed over. It goes when MoltenVK does (docs/ROADMAP.md, MAC.1).
[[nodiscard]] inline bool only_dropped_portability(const char* message) noexcept {
    return message && std::strstr(message, "VK_KHR_portability_subset is not a known extension string");
}
} // namespace sage2::render
