// SPDX-License-Identifier: Apache-2.0
// M9 water, near field: water that leaves the surface close to the player. The grid of world_near.slang is a height field and
// cannot throw anything; here its water does so as parcels of a quarter of a litre each.
//   spray_born    where a body strikes, a bore breaks or a current hits a wall, a cell gives up water and parcels take it over
//   spray_args    how many there are, for the dispatches and the draw
//   spray_clear, spray_step, spray_link, spray_press, spray_shift, spray_settle   one step of a position-based liquid
//   spray_land    what falls back returns to the cell below it; the rest moves up in the list
//   spray_light   light on each parcel
//   spray_vertex, spray_fragment   the picture
// The liquid is that of Macklin and Mueller (2013) with pressure only: parcels push each other apart but do not pull.
// Every parcel holds the same volume, one grid cell's millimetre, and only whole parcels change hands, so no water is lost.
// All loops are bounded, and with no parcels every dispatch but the first two has no groups. Cosmetic: nothing reads it back.
#include "world_near.slangh"

static const uint kDrops = 16384u, kBuckets = 16384u, kNone = 0xffffffffu; // near_spray.hpp
static const float kLongest = 5.0; // s that a parcel may stay out
static const float kG = 9.81, kPi = 3.14159265359;

struct Drop { float3 at; float age; float3 speed; float seed; float dense, pad0, pad1, pad2; }; // 48 and 32 bytes: a float3 for the rest would start on the next 16
struct Press { float3 drift; float push; float dense, pad0, pad1, pad2; }; // mean speed around it; how hard it is pressed
struct Lit { float3 at; float size; float3 speed; float seed; float3 light; float cover; float3 shine; float whole; float4 air; float dense, pad0, pad1, pad2; };
struct SprayUniforms { // SprayUniforms in engine/src/render/near_spray.hpp
    float4 foci[4];  // w = reach (m)
    float4 moved;    // to be added to what the last frame left; w = 1: parcels may be born
    float4 step;     // seconds of one step, seconds of this frame, volume of a parcel (m^3), its width (m)
    float4 wind;     // tests: x and z; how strongly the air takes a parcel along (1/s) at least and at most
    uint4  info;     // frame, foci
    float4 fixture;  // tests: parcels thrown at once, their speed upwards and along x, their distance in widths
};
struct SprayView { // SprayView in engine/src/render/near_spray.hpp
    float4 eye, right, up, forward; // right and up are longer by what fits half the picture at depth 1, w of eye = its shutter (s)
    float4 sun;                     // towards it
    float4 screen;                  // pixels and 1 / pixels
    float4 csm[3][4];
};

[[vk::binding(0, 0)]] ConstantBuffer<NearUniforms> grid;
[[vk::binding(1, 0)]] ConstantBuffer<SprayUniforms> spray;
[[vk::binding(2, 0)]] ConstantBuffer<SprayView> view;
[[vk::binding(3, 0)]] RWStructuredBuffer<float4> kept;   // of the grid, see world_near.slang
[[vk::binding(4, 0)]] RWStructuredBuffer<NearCell> cells;
[[vk::binding(5, 0)]] RWStructuredBuffer<int> back;      // per cell: parcels, their momentum along x and z (1/256 m/s), how hard they fell (1/16 m/s)
[[vk::binding(6, 0)]] RWStructuredBuffer<Drop> drops;    // this frame's
[[vk::binding(7, 0)]] RWStructuredBuffer<Drop> stay;     // the next one's
[[vk::binding(8, 0)]] RWStructuredBuffer<float4> places; // three times kDrops: two sides of the solver, and where they would fly freely
[[vk::binding(9, 0)]] RWStructuredBuffer<Press> press;
[[vk::binding(10, 0)]] RWStructuredBuffer<uint> links;   // first of each bucket, then the next of each parcel
[[vk::binding(11, 0)]] RWStructuredBuffer<uint> args;
// 0..2 dispatch over the parcels, 3..5 over the buckets, 6..9 draw, 10 parcels, 11 those that stay, 12 parcels of the last frame, 13 born, 14 landed
#ifdef SPRAY_PICTURE
[[vk::binding(12, 0)]] StructuredBuffer<Lit> lit;        // vertex shaders may not write
#else
[[vk::binding(12, 0)]] RWStructuredBuffer<Lit> lit;
#endif
[[vk::binding(13, 0)]] Texture2D<float4> scene;          // w = distance from the eye, 0 = sky
[[vk::binding(14, 0)]] Texture2D<float4> clear_sky;
[[vk::binding(15, 0)]] SamplerState clamped;
struct SprayPush { uint mode, pad0, pad1, pad2; };
[[vk::push_constant]] ConstantBuffer<SprayPush> pass;

int at(int2 c) { return c.y * kNearSide + c.x; }
bool inside(int2 c) { return all(c >= 0) && all(c < kNearSide); }
int2 near_edge(int2 c) { return clamp(c, 0, kNearSide - 1); }
float bell(float r2) { float k = saturate(1.0 - r2); return k * k; }
uint scramble(uint v) { v = (v ^ 61u) ^ (v >> 16); v *= 9u; v ^= v >> 4; v *= 0x27d4eb2du; return v ^ (v >> 15); }
float chance(inout uint s) { s = scramble(s + 0x9e3779b9u); return float(s >> 8) * (1.0 / 16777216.0); }
int2 cell_of(float2 p) { return int2(floor((p - grid.corner.xy) / grid.corner.z)); }
float ground_at(float2 p) {
    float2 g = clamp((p - grid.corner.xy) / grid.corner.z - 0.5, 0.0, float(kNearSide) - 1.001);
    int2 b = int2(g); float2 f = g - float2(b);
    return lerp(lerp(cells[at(b)].ground, cells[at(b + int2(1, 0))].ground, f.x), lerp(cells[at(b + int2(0, 1))].ground, cells[at(b + int2(1, 1))].ground, f.x), f.y);
}
float reach_at(float3 p) { // 1 near somebody, 0 beyond
    float r = 0.0;
    for (uint i = 0u; i < min(spray.info.y, 4u); ++i) r = max(r, saturate((spray.foci[i].w - distance(p, spray.foci[i].xyz)) * 0.25));
    return r;
}

#ifndef SPRAY_PICTURE
// ---- From the grid -------------------------------------------------------------------
struct Throw { float rate; float3 go; float2 from; float away; }; // m of water in this frame; speed; and outwards from a place
void add(inout Throw t, float rate, float3 go, float2 from, float away) {
    if (rate <= 0.0) return;
    if (rate > t.rate) { t.from = from; t.away = away; }
    t.go = (t.go * t.rate + go * rate) / (t.rate + rate); t.rate += rate;
}
[shader("compute")]
[numthreads(8, 8, 1)]
void spray_born_main(uint3 id : SV_DispatchThreadID) {
    int2 c = int2(id.xy);
    float dt = spray.step.y, size = grid.corner.z, volume = spray.step.z, width = spray.step.w;
    if (spray.moved.w == 0.0) return;
    float4 s = kept[at(c)];
    NearCell cell = cells[at(c)];
    float2 p = grid.corner.xy + (float2(c) + 0.5) * size;
    uint rng = scramble(uint(at(c)) + spray.info.x * 65537u);
#ifdef NEAR_FIXTURE
    if (spray.fixture.x > 0.0) { // a cube of parcels, all with one speed, 3 m above the middle
        uint n = uint(spray.fixture.x), side = uint(ceil(pow(float(n), 1.0 / 3.0) - 1e-3));
        if (at(c) * 64 >= int(n)) return;
        for (uint k = uint(at(c)) * 64u; k < min(uint(at(c)) * 64u + 64u, n); ++k) {
            uint i; InterlockedAdd(args[10], 1u, i);
            if (i >= kDrops) return;
            uint3 q = uint3(k % side, (k / side) % side, k / (side * side));
            Drop d; d.at = float3(0.0, 3.0, 0.0) + (float3(q) - 0.5 * float(side - 1u)) * (width * spray.fixture.w); d.age = 0.0;
            d.speed = float3(spray.fixture.z, spray.fixture.y, 0.0); d.seed = chance(rng); d.dense = 1.0; d.pad0 = d.pad1 = d.pad2 = 0.0;
            drops[i] = d;
            uint before; InterlockedAdd(args[13], 1u, before);
        }
        return;
    }
#endif
    if (s.x < 0.03 || cell.solid != 0u) return;
    float surface = cell.ground + s.x + cell.waves * cell.wave;
    float reach = reach_at(float3(p.x, surface, p.y));
    if (reach <= 0.0) return;
    float4 e = kept[at(near_edge(c + int2(1, 0)))], n = kept[at(near_edge(c + int2(0, 1)))];
    float2 speed = 0.5 * float2(s.y + e.y, s.z + n.z);
    float fast = length(speed);
    Throw t; t.rate = 0.0; t.go = 0.0; t.from = p; t.away = 0.0;

    uint count = min(uint(grid.step.z), kNearPushes);
    for (uint i = 0u; i < count; ++i) {
        NearPush q = grid.pushes[i];
        float2 d = p - q.at.xz;
        float l = length(d), r = q.at.w;
        if (l > r * 2.0 + 2.0) continue;
        if (q.effect.x == 0.0) {
            float deep = q.velocity.w;
            if (deep <= 0.0) continue;
            float ring = max(r * 1.1, 0.4), k = (l - ring) / 0.4, on = exp(-k * k);
            // Striking the surface: part of what makes way goes up in a crown. How much does not depend on the frame's length,
            // because at a high frame rate the body may enter in a frame without a step.
            float strike = max(-q.velocity.y, 0.0);
            float thrown = 0.32 * saturate((strike - 0.8) * 0.4) * kPi * r * r * max(deep - q.was.w, 0.0); // m^3
            add(t, thrown * on / (2.0 * kPi * ring * 0.4 * 1.77), float3(0.0, 0.85 * strike, 0.0), q.at.xz, 0.42 * strike);
            // Ploughing through it: thrown up ahead and to the sides.
            float2 run = q.velocity.xz - speed; float v = length(run);
            float ahead = v > 0.1 ? saturate(dot(run, d) / (v * max(l, 1e-3)) + 0.25) : 0.0;
            add(t, dt * 0.018 * max(v - 1.6, 0.0) * saturate(deep * 3.0) * on * ahead, float3(q.velocity.x * 0.55, 0.55 * v, q.velocity.z * 0.55), q.at.xz, 0.35 * v);
        } else if (q.effect.w <= 0.0) {
            float up = abs(surface - q.at.y) / r, near_ = bell(l * l / (r * r) + up * up);
            // A blast throws its column at once, and more of it upwards the nearer.
            float burst = q.effect.y > 0.0 && q.effect.z > 0.8 ? q.effect.y : 0.0;
            add(t, dt * 0.05 * burst * near_, float3(0.0, 0.8 * burst * near_, 0.0), q.at.xz, 0.4 * burst * near_);
            float2 run = q.velocity.xz - speed; float v = length(run); // somebody wading
            float ring = max(r * 0.9, 0.4), k = (l - ring) / 0.4, on = exp(-k * k) * saturate(1.6 - up);
            float ahead = v > 0.1 && any(q.velocity.xz != 0.0) ? saturate(dot(run, d) / (v * max(l, 1e-3)) + 0.25) : 0.0;
            add(t, dt * 0.018 * max(v - 1.6, 0.0) * on * ahead * saturate(1.5 - s.x), float3(q.velocity.x * 0.55, 0.55 * v, q.velocity.z * 0.55), q.at.xz, 0.35 * v);
        }
    }
    float own = 1.0 - cell.waves; // where the sea's own waves are drawn, the grid's do not break
    if (own > 0.0 && fast > 0.6) {
        float meets = max(-((e.y - s.y) + (n.z - s.z)) / size, 0.0);
        add(t, dt * own * 0.010 * max(meets - 1.0, 0.0) * min(s.x, 0.6), float3(speed.x * 1.15, 0.7 + 0.45 * fast, speed.y * 1.15), p, 0.0);
        float froude = fast / sqrt(kG * max(s.x, 0.05)); // rapids
        add(t, dt * own * 0.0012 * max(froude - 1.25, 0.0) * max(fast - 1.8, 0.0) * saturate(s.x * 6.0), float3(speed.x, 0.5 + 0.35 * fast, speed.y), p, 0.0);
    }
    if (own > 0.0) { // against something solid the water climbs
        [unroll] for (int k = 0; k < 4; ++k) {
            int2 way = k == 0 ? int2(1, 0) : k == 1 ? int2(-1, 0) : k == 2 ? int2(0, 1) : int2(0, -1);
            if (cells[at(near_edge(c + way))].solid == 0u) continue;
            float into = k == 0 ? s.y : k == 1 ? -e.y : k == 2 ? s.z : -n.z; // over the face on the other side
            add(t, dt * own * 0.022 * max(into - 0.9, 0.0) * min(s.x, 1.0), float3(-0.25 * into * float(way.x), 0.95 * into, -0.25 * into * float(way.y)), p, 0.0);
        }
    }
    if (t.rate <= 0.0) return;
    float layer = volume / (size * size); // depth of one parcel in a cell
    uint want = uint(min(floor(t.rate * reach / layer + chance(rng)), 24.0));
    want = min(want, uint(max(0.5 * s.x / layer, 0.0)));
    if (want == 0u) return;
    uint first; InterlockedAdd(args[10], want, first);
    uint room = first < kDrops ? min(want, kDrops - first) : 0u;
    for (uint k = 0u; k < room; ++k) {
        Drop d;
        float2 o = frac(float2(chance(rng), chance(rng)) + float(k) * float2(0.7548777, 0.5698403)) - 0.5; // spread evenly
        float2 xz = p + o * size, out_ = xz - t.from;
        float strong = lerp(0.45, 1.15, sqrt(chance(rng)));
        d.speed = t.go * strong + float3(out_.x, 0.0, out_.y) * (t.away * strong / max(length(out_), 0.05));
        d.speed += (float3(chance(rng), chance(rng), chance(rng)) - 0.5) * (0.35 * length(d.speed));
        d.at = float3(xz.x, surface + 0.02 + chance(rng) * max(d.speed.y * dt, 0.5 * width), xz.y);
        d.age = 0.0; d.seed = chance(rng); d.dense = 1.0; d.pad0 = d.pad1 = d.pad2 = 0.0;
        drops[first + k] = d;
    }
    s.x -= float(room) * layer;
    kept[at(c)] = s;
    uint before; InterlockedAdd(args[13], room, before);
}
[shader("compute")]
[numthreads(1, 1, 1)]
void spray_args_main() {
    uint n = min(args[10], kDrops);
    if (pass.mode != 0u) { n = args[11]; args[11] = 0u; args[12] = n; } // after landing: the list that stays is the next frame's
    args[10] = n;
    args[0] = (n + 63u) / 64u; args[1] = 1u; args[2] = 1u;
    args[3] = n > 0u ? kBuckets / 256u : 0u; args[4] = 1u; args[5] = 1u;
    args[6] = 6u; args[7] = n; args[8] = 0u; args[9] = 0u;
}

// ---- One step ------------------------------------------------------------------------
float smoothing() { return spray.step.w * 2.4; }
int3 bin(float3 p) { return int3(floor(p / smoothing())); }
uint bucket(int3 b) { return (uint(b.x) * 73856093u ^ uint(b.y) * 19349663u ^ uint(b.z) * 83492791u) & (kBuckets - 1u); }
[shader("compute")]
[numthreads(256, 1, 1)]
void spray_clear_main(uint3 id : SV_DispatchThreadID) { links[id.x] = kNone; }

#ifdef NEAR_FIXTURE
float3 air_at(float3 p) { return float3(spray.wind.x, 0.0, spray.wind.y); }
#else
#define SAGE2_WORLD_SET
#include "world_common.slangh"
float3 air_at(float3 p) { return wind_at(wind_params(fields), p, max(p.y - ground_at(p.xz), 0.25)); }
#endif

[shader("compute")]
[numthreads(64, 1, 1)]
void spray_step_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    Drop d = drops[i];
    float dt = spray.step.x;
    if (pass.mode == 0u && i < args[12]) d.at += spray.moved.xyz;
    float take = lerp(spray.wind.w, spray.wind.z, saturate(d.dense)); // spray that has come apart is held by the air, a sheet hardly
    float3 a = float3(0.0, -kG, 0.0);
    if (take > 0.0) a += (air_at(d.at) - d.speed) * take;
    float3 free = d.at + d.speed * dt + 0.5 * a * dt * dt; // exact as long as the pull is constant
    d.speed += a * dt;
    drops[i] = d;
    places[i] = float4(free, 0.0); places[i + 2u * kDrops] = float4(free, 0.0);
}
[shader("compute")]
[numthreads(64, 1, 1)]
void spray_link_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    uint first; InterlockedExchange(links[bucket(bin(places[i].xyz))], i, first);
    links[kBuckets + i] = first;
}
// `body` sees every other parcel j within reach at the distance `gap` = own place - its place. The bins are those of the free flight.
#define AROUND(i, from, body)                                                                     \
{                                                                                                 \
    int3 middle = bin(places[i + 2u * kDrops].xyz); uint met = 0u;                                \
    for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {   \
        int3 b = middle + int3(x, y, z); uint j = links[bucket(b)];                               \
        for (uint walked = 0u; j != kNone && walked < 24u && met < 48u; ++walked) {               \
            if (j != i && all(bin(places[j + 2u * kDrops].xyz) == b)) {                           \
                float3 gap = places[i + from].xyz - places[j + from].xyz; float r2 = dot(gap, gap); \
                if (r2 < h * h) { ++met; body }                                                   \
            }                                                                                     \
            j = links[kBuckets + j];                                                              \
        }                                                                                         \
    }                                                                                             \
}
float3 slope_of(float3 gap, float r2, float h, uint i, uint j) { // of the pressure kernel, for one parcel's volume
    float r = sqrt(r2);
    float3 way = r > 1e-4 ? gap / r : normalize(float3(0.3, 1.0, 0.2)) * (i < j ? 1.0 : -1.0);
    return way * (-45.0 / (kPi * pow(h, 6.0)) * (h - r) * (h - r) * spray.step.z);
}
[shader("compute")]
[numthreads(64, 1, 1)]
void spray_press_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    uint from = pass.mode * kDrops;
    float h = smoothing(), k = 315.0 / (64.0 * kPi * pow(h, 9.0)) * spray.step.z, sum = k * pow(h * h, 3.0), squares = 0.0, share = 0.0;
    float3 all_ = 0.0, drift = 0.0;
    AROUND(i, from, {
        float w = k * (h * h - r2) * (h * h - r2) * (h * h - r2);
        float3 g = slope_of(gap, r2, h, i, j);
        sum += w; all_ += g; squares += dot(g, g);
        drift += drops[j].speed * w; share += w;
    })
    Press o; o.pad0 = o.pad1 = o.pad2 = 0.0; o.dense = sum;
    o.push = -max(sum - 1.0, 0.0) / (squares + dot(all_, all_) + 2.0 / (h * h));
    o.drift = share > 0.0 ? drift / share : drops[i].speed;
    press[i] = o;
}
[shader("compute")]
[numthreads(64, 1, 1)]
void spray_shift_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    uint from = pass.mode * kDrops, to = (1u - pass.mode) * kDrops;
    float h = smoothing(), own = press[i].push;
    float3 move = 0.0;
    AROUND(i, from, { move += (own + press[j].push) * slope_of(gap, r2, h, i, j); })
    float l = length(move), most = 0.25 * spray.step.w;
    if (l > most) move *= most / l;
    places[i + to] = float4(places[i + from].xyz + move, 0.0);
}
void hold_off(inout float3 x, inout float3 speed, float3 way, float by) { // out of something solid, along `way`
    x += way * by;
    float into = dot(speed, way);
    if (into < 0.0) speed = (speed - way * into) * 0.8 - way * (into * 0.25);
}
[shader("compute")]
[numthreads(64, 1, 1)]
void spray_settle_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    Drop d = drops[i]; Press q = press[i];
    float dt = spray.step.x;
    float3 x = places[i].xyz, given = (x - places[i + 2u * kDrops].xyz) / dt;
    float l = length(given);
    d.speed += given * min(1.0, 0.15 / max(l, 1e-6)); // being pressed apart moves parcels, but may not shoot them away
    d.speed = lerp(d.speed, q.drift, 0.06 * saturate(q.dense));
    for (int b = 0; b < min(grid.shift.w, int(kNearBoxes)); ++b) {
        float3 lo = grid.box_min[b].xyz - 0.03, hi = grid.box_max[b].xyz + 0.03;
        if (any(x <= lo) || any(x >= hi)) continue;
        float3 a = x - lo, c = hi - x, m = min(a, c);
        m.y = c.y; // nothing leaves through the underside
        int k = m.x < m.y ? (m.x < m.z ? 0 : 2) : (m.y < m.z ? 1 : 2);
        float3 way = 0.0; way[k] = k != 1 && a[k] < c[k] ? -1.0 : 1.0;
        hold_off(x, d.speed, way, m[k]);
    }
    uint count = min(uint(grid.step.z), kNearPushes);
    for (uint n = 0u; n < count; ++n) {
        NearPush o = grid.pushes[n];
        if (o.effect.x != 0.0 || o.velocity.w <= 0.0) continue;
        float3 off = x - (o.at.xyz + float3(0.0, o.at.w, 0.0)); float r = length(off);
        if (r >= o.at.w || r < 1e-4) continue;
        d.speed -= o.velocity.xyz; hold_off(x, d.speed, off / r, o.at.w - r); d.speed += o.velocity.xyz;
    }
    d.at = x; d.dense = lerp(d.dense, q.dense, 0.15);
    drops[i] = d;
}

// ---- Back to the grid ----------------------------------------------------------------
[shader("compute")]
[numthreads(64, 1, 1)]
void spray_land_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    Drop d = drops[i];
    d.age += spray.step.y;
    int2 c = near_edge(cell_of(d.at.xz));
    NearCell cell = cells[at(c)];
    float4 s = kept[at(c)];
    float surface = cell.ground + s.x + cell.waves * cell.wave;
    bool down = d.at.y <= ground_at(d.at.xz) + 0.01 || (s.x > 0.002 && d.at.y < surface && (d.speed.y < 0.0 || d.at.y < surface - 0.3));
    if (!down && d.age < kLongest && reach_at(d.at - normalize(d.at - spray.foci[0].xyz + 1e-4) * 2.0) > 0.0) {
        uint k; InterlockedAdd(args[11], 1u, k);
        stay[k] = d;
        return;
    }
    for (int k = 0; k < 9 && cells[at(c)].solid != 0u; ++k) c = near_edge(cell_of(d.at.xz) + int2(k % 3 - 1, k / 3 - 1)); // beside a wall, not in it
    int before, base = at(c) * 4;
    InterlockedAdd(back[base], 1, before);
    InterlockedAdd(back[base + 1], int(clamp(d.speed.x, -20.0, 20.0) * 256.0), before);
    InterlockedAdd(back[base + 2], int(clamp(d.speed.z, -20.0, 20.0) * 256.0), before);
    InterlockedAdd(back[base + 3], int(min(length(d.speed), 20.0) * 16.0), before);
    uint was; InterlockedAdd(args[14], 1u, was);
}

// ---- The picture ---------------------------------------------------------------------
#ifndef NEAR_FIXTURE
float sun_on(float3 p) {
    for (uint c = 0u; c < 3u; ++c) {
        float4 h = float4(p, 1.0);
        float3 q = float3(dot(view.csm[c][0], h), dot(view.csm[c][1], h), dot(view.csm[c][2], h));
        if (max(abs(q.x), abs(q.y)) > 0.98 || q.z <= 0.0 || q.z >= 1.0) continue;
        float texel = c == 0u ? ws.csm.x : c == 1u ? ws.csm.y : ws.csm.z;
        float4 g = csm_map.GatherRed(csm_sampler, float3(q.xy * 0.5 + 0.5, float(c)));
        return dot(step(g, q.z + texel * length(view.csm[c][2].xyz) * 1.6), 0.25);
    }
    return 1.0;
}
float3 dome(float3 d) {
    d = normalize(d);
    return ws.cloud_layer.w < 0.5 ? min(clear_sky.SampleLevel(clamped, sky_place(d), 0.0).rgb, 6.0) : cloudy_dome.SampleLevel(clamped, sky_place(d), 0.0).rgb;
}
[shader("compute")]
[numthreads(64, 1, 1)]
void spray_light_main(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= args[10]) return;
    Drop d = stay[i];
    float3 to = d.at - view.eye.xyz, l = normalize(view.sun.xyz);
    float depth = dot(to, view.forward.xyz), far = length(to);
    Lit o;
    o.at = d.at; o.speed = d.speed; o.seed = d.seed;
    o.whole = saturate(d.dense + 0.6) * saturate(1.3 - d.age * 1.6); // still one piece of water, or drops by now
    o.size = spray.step.w * lerp(1.5 + 1.7 * saturate(d.age * 1.2), 1.35, o.whole);
    o.cover = saturate(1.0 - (d.age - 0.7 * kLongest) / (0.3 * kLongest)) * saturate((far - 0.5) * 0.6); // hardly any right before the lens
    float sun_left = sun_on(d.at) * cloud_shadow(d.at, l);
    float along = dot(to / max(far, 1e-3), l), g = 0.72;
    float ahead = (1.0 - g * g) / (4.0 * kPi * pow(max(1.0 + g * g - 2.0 * g * along, 1e-3), 1.5)); // drops send most light onwards
    float3 sky = dome(float3(0.1, 1.0, 0.1)) * 0.5 + dome(float3(-to.x, 0.25, -to.z)) * 0.3 + dome(float3(to.x, 0.25, to.z)) * 0.2;
    o.light = ws.sun_color.rgb * (sun_left * (0.12 + 0.45 * ahead)) + sky * 0.62;
    o.shine = ws.sun_color.rgb * sun_left;
    o.air = float4(0.0, 0.0, 0.0, 0.0);
    if (ws.fog_volume.w > 0.5 && depth > 0.05) {
        FogDepth f; f.begin = ws.fog_volume.x; f.end = ws.fog_volume.y; f.ratio = ws.fog_volume.z;
        float2 uv = float2(dot(to, view.right.xyz), -dot(to, view.up.xyz)) / depth * 0.5 + 0.5;
        o.air = fog_between(fog_sums, clamped, f, saturate(uv), depth);
    }
    o.dense = d.dense; o.pad0 = o.pad1 = o.pad2 = 0.0;
    lit[i] = o;
}
#endif
#endif

#ifdef SPRAY_PICTURE
struct Corner {
    float4 place : SV_Position;
    [[vk::location(0)]] float2 uv : UV;
    [[vk::location(1)]] nointerpolation uint which : WHICH;
    [[vk::location(2)]] nointerpolation float2 pixels : PIXELS; // half its width and length
    [[vk::location(3)]] float3 way : WAY;                       // from the eye
    [[vk::location(4)]] nointerpolation float cover : COVER;
};
[shader("vertex")]
Corner spray_vertex(uint vertex : SV_VertexID, uint which : SV_InstanceID) {
    static const float2 kCorner[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
    Lit d = lit[which];
    Corner o;
    float3 to = d.at - view.eye.xyz, w = to / max(length(to), 1e-4);
    float depth = dot(to, view.forward.xyz);
    float3 run = d.speed - w * dot(d.speed, w); float pace = length(run);
    float3 longer = pace > 0.2 ? run / pace : normalize(cross(w, view.right.xyz)), across = normalize(cross(longer, w));
    // Never thinner than a pixel: smaller ones cover less of it instead.
    float pixel = 2.0 * depth * view.screen.z / length(view.right.xyz), wide = max(d.size, 0.9 * pixel), long_ = wide + pace * (view.eye.w + 0.016 * d.whole); // sheets tear into threads along their way
    float2 c = kCorner[vertex];
    float3 p = to + across * (c.x * wide) + longer * (c.y * long_);
    float z = dot(p, view.forward.xyz);
    o.place = depth < 0.12 || d.cover <= 0.0 ? float4(0.0, 0.0, -1.0, 1.0) : float4(dot(p, view.right.xyz), -dot(p, view.up.xyz), 0.5 * z, z);
    o.uv = c; o.which = which; o.pixels = float2(wide, long_) / max(pixel, 1e-6); o.way = p;
    o.cover = d.cover * (d.size / wide) * (d.size / wide);
    return o;
}
float grain(float2 p, uint seed) { // smooth noise, 0 .. 1
    float2 b = floor(p), f = p - b; f = f * f * (3.0 - 2.0 * f);
    float4 v;
    [unroll] for (int k = 0; k < 4; ++k) v[k] = float(scramble(seed + uint(int(b.x) + 64 + (k & 1)) * 131u + uint(int(b.y) + 64 + (k >> 1)) * 7919u) >> 16) * (1.0 / 65535.0);
    return lerp(lerp(v.x, v.y, f.x), lerp(v.z, v.w, f.x), f.y);
}
float dots(float2 p, float stretch, uint seed, float blur) { // drops in fields, a few large, many small, some fields empty
    float2 q = float2(p.x, p.y * stretch) * 4.2, b = floor(q); float sum = 0.0;
    for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
        float2 f = b + float2(i, j);
        uint s = scramble(seed + uint(int(f.x) + 64) * 131u + uint(int(f.y) + 64) * 7919u);
        float2 off = float2(chance(s), chance(s)); float big = chance(s), r = 0.035 + 0.20 * big * big * big * big;
        float dim = saturate(r / blur); // smaller than a pixel: it covers less of it
        r = max(r, blur * 0.5);
        sum = max(sum, dim * dim * (1.0 - smoothstep(r - 0.5 * blur, r + 0.5 * blur, length((q - f - off) * float2(1.0, 1.0 / stretch)))));
    }
    return sum;
}
[shader("fragment")]
float4 spray_fragment(Corner i) : SV_Target0 {
    Lit d = lit[i.which];
    float r2 = dot(i.uv, i.uv);
    if (r2 >= 1.0) discard;
    float far = length(i.way), behind = scene.Load(int3(int2(i.place.xy), 0)).w;
    float open_ = behind <= 0.001 ? 1.0 : saturate((behind - far) / (0.6 * d.size) + 0.4); // softly into what it touches
    if (open_ <= 0.0) discard;
    float soft = (1.0 - r2) * (1.0 - r2);
    uint seed = uint(d.seed * 65535.0);
    // A ragged piece of water that tears, and the drops it has come apart into with the finest of them as a haze around.
    float stretch = clamp(i.pixels.y / max(i.pixels.x, 1e-3), 1.0, 3.0), blur = 4.2 / max(i.pixels.x, 1.0);
    float2 q = float2(i.uv.x, i.uv.y * lerp(stretch, 0.55, d.whole));
    float torn = grain(q * 2.1 + 7.0, seed) * 0.65 + grain(q * 4.7, seed + 77u) * 0.35;
    float thin = lerp(1.45, 0.22, d.whole), piece = smoothstep(thin, thin + 0.5, soft * 1.0 + (torn - 0.5) * 1.5) * 0.5; // eaten away until nothing is left
    float loose = max(dots(i.uv, stretch, seed, min(blur, 1.0)) * saturate(soft * 5.0) * 0.6, soft * torn * 0.035);
    float cover = max(loose * (1.0 - 0.6 * d.whole), piece) * i.cover * open_;
    // A piece of water still lets light through and mirrors the sun here and there; drops are white, darker among many others.
    float3 w = i.way / far, side = normalize(cross(w, float3(0.0, 1.0, 1e-3))), up = cross(side, w);
    float2 tilt = i.uv * 0.8 + (float2(grain(q * 3.3 + 3.0, seed + 5u), grain(q * 3.3 + 9.0, seed + 9u)) - 0.5) * 1.6;
    float3 n = normalize(side * tilt.x + up * tilt.y - w);
    float glint = pow(saturate(dot(n, normalize(normalize(view.sun.xyz) - w))), 160.0) * 1.6 * d.whole;
    float among = lerp(1.0, 0.60, saturate(d.dense * 1.4));
    float3 color = d.light * lerp(float3(among, among, among), float3(0.50, 0.62, 0.64) * (0.65 + 0.6 * torn), d.whole) + d.shine * glint;
    color = color * (1.0 - d.air.a) + d.air.rgb;
    return float4(color * cover, cover);
}
#endif
