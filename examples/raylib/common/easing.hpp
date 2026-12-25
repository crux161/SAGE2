// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shapes.hpp"
namespace sample::motion {
// Normalized scalar curves. Build the out and symmetric variants by reflecting
// the time and value axes. The testbed can intentionally run past its endpoint.
enum Curve {
    linear,
    linearIn,
    linearOut,
    linearBoth,
    sineIn,
    sineOut,
    sineBoth,
    circIn,
    circOut,
    circBoth,
    cubicIn,
    cubicOut,
    cubicBoth,
    quadIn,
    quadOut,
    quadBoth,
    expoIn,
    expoOut,
    expoBoth,
    backIn,
    backOut,
    backBoth,
    bounceOut,
    bounceIn,
    bounceBoth,
    elasticIn,
    elasticOut,
    elasticBoth,
    stationary
};
inline const char *names[]{
    "Linear",         "Linear in",      "Linear out",      "Linear both",      "Sine in",
    "Sine out",       "Sine both",      "Circular in",     "Circular out",     "Circular both",
    "Cubic in",       "Cubic out",      "Cubic both",      "Quadratic in",     "Quadratic out",
    "Quadratic both", "Exponential in", "Exponential out", "Exponential both", "Back in",
    "Back out",       "Back both",      "Bounce out",      "Bounce in",        "Bounce both",
    "Elastic in",     "Elastic out",    "Elastic both",    "Stationary"};
inline float bounce(float t) {
    // Each rebound halves the flight time, with constant downward acceleration.
    float x = t * 2.75f;
    if (x < 1)
        return x * x;
    float middle = x < 2 ? 1.5f : x < 2.5f ? 2.25f : 2.625f;
    float height = x < 2 ? .25f : x < 2.5f ? .0625f : .015625f;
    return 1 - height + (x - middle) * (x - middle);
}
inline float ease(int curve, float t) {
    if (curve == stationary)
        return 0;
    if (curve < sineIn || t == 0 || t == 1)
        return t;
    int type = (curve - 4) / 3, mode = (curve - 4) % 3;
    if (curve == bounceIn)
        mode = 0;
    if (curve == bounceOut)
        mode = 1;
    auto in = [&](float u) {
        switch (type) {
        case 0:
            return 1 - std::cos(u * 90 * rad);
        case 1:
            return 1 - std::sqrt(std::max(0.f, 1 - u * u));
        case 2:
            return u * u * u;
        case 3:
            return u * u;
        case 4:
            return std::exp2(std::min(20.f, 10 * (u - 1)));
        case 5: {
            float k = mode == 2 ? 2.59491f : 1.70158f;
            return u * u * (u + k * (u - 1));
        }
        case 6:
            return 1 - bounce(1 - u);
        default:
            return std::exp2(std::min(20.f, 10 * (u - 1))) *
                   std::cos((1 - u) * (mode == 2 ? 800 : 1200) * rad);
        }
    };
    if (!mode)
        return in(t);
    if (mode == 1)
        return 1 - in(1 - t);
    return t < .5f ? .5f * in(t * 2) : 1 - .5f * in(2 - 2 * t);
}
} // namespace sample::motion
