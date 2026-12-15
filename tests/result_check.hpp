// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "check.h"
#include <expected>

template<class T, class E> E error_of(const std::expected<T, E>& result) {
    CHECK(!result);
    return result.error();
}
